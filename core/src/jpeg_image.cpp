// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
//
// Written from ITU T.81 and the JFIF text. Rounding of the inverse transform, the colours and the smoothing of
// coarser colour samples follow what libjpeg does, so that a picture looks as it does in KiCad.

#include "jpeg_image.h"

#include <algorithm>
#include <cstring>

namespace kp
{
namespace
{
/// Where the coefficients of a block go, in the order of the file.
const uint8_t ZIGZAG[64] = { 0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
                             41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
                             30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63 };

int be16( const uint8_t* p )
{
    return p[0] << 8 | p[1];
}

uint8_t clampByte( int64_t v )
{
    return (uint8_t) ( v < 0 ? 0 : v > 255 ? 255 : v );
}

bool isRestart( int aMarker )
{
    return aMarker >= 0xD0 && aMarker <= 0xD7;
}

/// One marker with what belongs to it.
struct Segment
{
    int            marker = 0;
    const uint8_t* data = nullptr;
    size_t         size = 0;
};

/// Goes to the next marker that has contents, over anything in between; false at the end of the file or picture.
bool nextSegment( const uint8_t*& p, const uint8_t* aEnd, Segment& aOut )
{
    for( ;; )
    {
        while( p < aEnd && *p != 0xFF )
            ++p;

        while( p < aEnd && *p == 0xFF )
            ++p;

        if( p >= aEnd )
            return false;

        aOut.marker = *p++;

        if( aOut.marker == 0xD9 )
            return false;

        if( aOut.marker > 0x01 && aOut.marker != 0xD8 && !isRestart( aOut.marker ) )
            break;
    }

    if( aEnd - p < 2 || be16( p ) < 2 || be16( p ) > aEnd - p )
        return false;

    aOut.data = p + 2;
    aOut.size = be16( p ) - 2;
    p += be16( p );
    return true;
}

bool isJfif( const Segment& aSegment )
{
    return aSegment.marker == 0xE0 && aSegment.size >= 12 && std::memcmp( aSegment.data, "JFIF", 5 ) == 0;
}

struct Huffman
{
    bool     valid = false;
    uint8_t  values[256] = {};
    int      last[17] = {};   ///< the largest code of a length, -1 = none
    int      offset[17] = {}; ///< code + offset = place in values
    uint16_t fast[512] = {};  ///< for the next 9 bits: length << 8 | value, 0 = a longer code

    bool Set( const uint8_t* aCounts, const uint8_t* aValues, int aTotal )
    {
        *this = Huffman();
        std::memcpy( values, aValues, aTotal );

        for( int length = 1, code = 0, at = 0; length <= 16; ++length, code <<= 1 )
        {
            const int count = aCounts[length - 1];

            if( code + count > 1 << length )
                return false;

            offset[length] = at - code;
            last[length] = count ? code + count - 1 : -1;

            for( int i = 0; length <= 9 && i < count << ( 9 - length ); ++i )
                fast[( code << ( 9 - length ) ) + i] = (uint16_t) ( length << 8 | values[at + ( i >> ( 9 - length ) )] );

            code += count;
            at += count;
        }

        valid = true;
        return true;
    }
};

/// The bits of a scan up to the next marker, zeros after that.
class Bits
{
public:
    void Start( const uint8_t* aBegin, const uint8_t* aEnd )
    {
        m_p = aBegin;
        m_end = aEnd;
        m_buffer = 0;
        m_count = m_zeros = 0;
        m_stopped = false;
    }

    int Peek( int aCount )
    {
        if( m_count < aCount )
            fill();

        return (int) ( m_buffer >> ( m_count - aCount ) & ( ( 1u << aCount ) - 1 ) );
    }

    int Get( int aCount )
    {
        if( aCount == 0 )
            return 0;

        const int v = Peek( aCount );
        m_count -= aCount;
        return v;
    }

    int Symbol( const Huffman& aTable )
    {
        if( const int found = aTable.fast[Peek( 9 )] )
        {
            m_count -= found >> 8;
            return found & 255;
        }

        const int next = Peek( 16 );

        for( int length = 10; length <= 16; ++length )
        {
            const int code = next >> ( 16 - length );

            if( code <= aTable.last[length] )
            {
                m_count -= length;
                return aTable.values[( code + aTable.offset[length] ) & 255];
            }
        }

        m_count -= 16; // no such code: damaged
        return 0;
    }

    /// A number of so many bits; those that start with 0 are the negative ones.
    int Signed( int aCount )
    {
        const int v = Get( aCount );
        return aCount && v < 1 << ( aCount - 1 ) ? v - ( 1 << aCount ) + 1 : v;
    }

    /// More bits were taken than the file has here.
    bool Ended() const { return m_count < m_zeros; }

    /// Not past the next marker.
    const uint8_t* Position() const { return m_p; }

private:
    void fill()
    {
        while( m_count <= 48 )
        {
            uint8_t byte = 0;

            if( !m_stopped && m_p < m_end )
            {
                byte = *m_p;

                if( byte == 0xFF )
                {
                    const uint8_t* q = m_p;

                    while( q < m_end && *q == 0xFF )
                        ++q;

                    m_stopped = q == m_end || *q != 0;
                    m_p = m_stopped ? m_p : q + 1;
                }
                else
                {
                    ++m_p;
                }
            }
            else
            {
                m_stopped = true;
            }

            if( m_stopped )
            {
                byte = 0;
                m_zeros += 8;
            }

            m_buffer = m_buffer << 8 | byte;
            m_count += 8;
        }
    }

    const uint8_t* m_p = nullptr;
    const uint8_t* m_end = nullptr;
    uint64_t       m_buffer = 0;
    int            m_count = 0;
    int            m_zeros = 0; ///< bits put in after the end; they are the last ones in the buffer
    bool           m_stopped = false;
};

struct Component
{
    int                  id = 0, h = 0, v = 0, table = 0;
    int                  width = 0, height = 0;           ///< samples
    int                  blocksWide = 0, blocksHigh = 0;  ///< with those that only fill up the last group
    bool                 started = false;
    uint16_t             quant[64] = {};
    int                  dcTable = 0, acTable = 0, predictor = 0;
    std::vector<int16_t> coefficients;                    ///< of progressive files
    std::vector<uint8_t> samples;                         ///< blocksWide * 8 in a line

    size_t         Stride() const { return (size_t) blocksWide * 8; }
    const uint8_t* Line( int y ) const { return samples.data() + Stride() * std::clamp( y, 0, height - 1 ); }
};

/// One line or column of the inverse transform (Loeffler, Ligtenberg, Moschytz) with 13 bit factors.
void transform( const int64_t* aIn, int aStep, int64_t* aOut )
{
    const int64_t s0 = aIn[0], s1 = aIn[aStep], s2 = aIn[2 * aStep], s3 = aIn[3 * aStep];
    const int64_t s4 = aIn[4 * aStep], s5 = aIn[5 * aStep], s6 = aIn[6 * aStep], s7 = aIn[7 * aStep];

    const int64_t turn = ( s2 + s6 ) * 4433;
    const int64_t low = turn - s6 * 15137, high = turn + s2 * 6270;
    const int64_t sum = ( s0 + s4 ) * 8192, difference = ( s0 - s4 ) * 8192;
    const int64_t even[4] = { sum + high, difference + low, difference - low, sum - high };

    const int64_t both = ( s7 + s3 + s5 + s1 ) * 9633;
    const int64_t a = ( s7 + s1 ) * -7373, b = ( s5 + s3 ) * -20995;
    const int64_t c = ( s7 + s3 ) * -16069 + both, d = ( s5 + s1 ) * -3196 + both;
    const int64_t odd[4] = { s1 * 12299 + a + d, s3 * 25172 + b + c, s5 * 16819 + b + d, s7 * 2446 + a + c };

    for( int i = 0; i < 4; ++i )
    {
        aOut[i] = even[i] + odd[i];
        aOut[7 - i] = even[i] - odd[i];
    }
}

/// Coefficients to 8 x 8 samples.
void toSamples( const int16_t* aBlock, const uint16_t* aQuant, uint8_t* aOut, size_t aStride )
{
    int64_t columns[64], in[64], line[8];
    int     used = 0;

    for( int i = 0; i < 64; ++i )
    {
        in[i] = std::clamp( (int) aBlock[i] * aQuant[i], -65536, 65535 );
        used |= i ? aBlock[i] : 0;
    }

    if( !used )
    {
        for( int y = 0; y < 8; ++y )
            std::memset( aOut + aStride * y, clampByte( ( ( in[0] + 4 ) >> 3 ) + 128 ), 8 );

        return;
    }

    for( int x = 0; x < 8; ++x )
    {
        transform( in + x, 8, line );

        for( int y = 0; y < 8; ++y )
            columns[y * 8 + x] = ( line[y] + 1024 ) >> 11;
    }

    for( int y = 0; y < 8; ++y )
    {
        transform( columns + y * 8, 1, line );

        for( int x = 0; x < 8; ++x )
            aOut[aStride * y + x] = clampByte( ( ( line[x] + 131072 ) >> 18 ) + 128 );
    }
}

class Decoder
{
public:
    Decoder( const uint8_t* aData, size_t aSize, size_t aMaxPixels ) :
            m_p( aData ), m_end( aData + aSize ), m_size( aSize ), m_maxPixels( aMaxPixels )
    {
    }

    bool Read( Pixels& aOut )
    {
        Segment segment;
        int     scans = 0;

        if( m_size < 4 || be16( m_p ) != 0xFFD8 )
            return false;

        while( scans < 1000 && nextSegment( m_p, m_end, segment ) )
        {
            const int marker = segment.marker;

            if( marker == 0xDA )
            {
                if( m_components.empty() || !scan( segment ) )
                    break;

                ++scans;
            }
            else if( marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC )
            {
                if( marker > 0xC2 || !m_components.empty() || !frame( segment ) )
                    return false;

                m_progressive = marker == 0xC2;
            }
            else if( !setting( segment ) )
            {
                break;
            }
        }

        if( !scans )
            return false;

        for( Component& c : m_components )
            finish( c );

        paint( aOut );
        return true;
    }

private:
    /// Tables and the markers that tell what the components are; the rest is passed over.
    bool setting( const Segment& s )
    {
        switch( s.marker )
        {
        case 0xDB: return quantTables( s.data, s.data + s.size );
        case 0xC4: return huffmanTables( s.data, s.data + s.size );
        case 0xE0: m_jfif = m_jfif || isJfif( s ); break;

        case 0xDD:
            if( s.size < 2 )
                return false;

            m_restart = be16( s.data );
            break;

        case 0xEE:
            if( s.size >= 12 && std::memcmp( s.data, "Adobe", 5 ) == 0 )
                m_adobe = s.data[11];

            break;
        }

        return true;
    }

    bool quantTables( const uint8_t* p, const uint8_t* aEnd )
    {
        while( p < aEnd )
        {
            const int wide = *p >> 4, id = *p & 15;
            ++p;

            if( wide > 1 || id > 3 || aEnd - p < 64 * ( wide + 1 ) )
                return false;

            for( int i = 0; i < 64; ++i, p += wide + 1 )
                m_quant[id][ZIGZAG[i]] = (uint16_t) ( wide ? be16( p ) : *p );

            m_quantSet[id] = true;
        }

        return true;
    }

    bool huffmanTables( const uint8_t* p, const uint8_t* aEnd )
    {
        while( p < aEnd )
        {
            int total = 0;

            if( aEnd - p < 17 )
                return false;

            const int kind = *p >> 4, id = *p & 15;

            for( int i = 1; i <= 16; ++i )
                total += p[i];

            if( kind > 1 || id > 3 || total > 256 || aEnd - p - 17 < total || !m_huffman[kind][id].Set( p + 1, p + 17, total ) )
                return false;

            p += 17 + total;
        }

        return true;
    }

    bool frame( const Segment& s )
    {
        const int count = s.size >= 6 ? s.data[5] : 0;

        if( ( count != 1 && count != 3 && count != 4 ) || s.size < 6 + 3 * (size_t) count || s.data[0] != 8 )
            return false;

        m_height = be16( s.data + 1 );
        m_width = be16( s.data + 3 );

        if( !m_width || !m_height || (size_t) m_width * m_height > m_maxPixels )
            return false;

        std::vector<Component> all( count );

        for( int i = 0; i < count; ++i )
        {
            const uint8_t* p = s.data + 6 + 3 * i;
            Component&     c = all[i];
            c.id = p[0];
            c.h = p[1] >> 4;
            c.v = p[1] & 15;
            c.table = p[2];

            if( c.h < 1 || c.h > 4 || c.v < 1 || c.v > 4 || c.table > 3 )
                return false;

            m_maxH = std::max( m_maxH, c.h );
            m_maxV = std::max( m_maxV, c.v );
        }

        m_groupsWide = ( m_width + 8 * m_maxH - 1 ) / ( 8 * m_maxH );
        m_groupsHigh = ( m_height + 8 * m_maxV - 1 ) / ( 8 * m_maxV );
        size_t blocks = 0;

        for( Component& c : all )
        {
            c.width = ( m_width * c.h + m_maxH - 1 ) / m_maxH;
            c.height = ( m_height * c.v + m_maxV - 1 ) / m_maxV;
            c.blocksWide = m_groupsWide * c.h;
            c.blocksHigh = m_groupsHigh * c.v;
            blocks += (size_t) c.blocksWide * c.blocksHigh;
        }

        // a few bytes must not take a lot of memory; even one colour needs a bit for every block
        if( m_size < blocks / 2000 )
            return false;

        m_visits = blocks * 32 + 100000;
        m_components = std::move( all );
        return true;
    }

    /// The first scan of a component: memory for it, and the table that holds from now on.
    bool start( Component& c )
    {
        if( c.started )
            return true;

        if( !m_quantSet[c.table] )
            return false;

        const size_t blocks = (size_t) c.blocksWide * c.blocksHigh;
        std::copy( m_quant[c.table], m_quant[c.table] + 64, c.quant );
        c.samples.assign( blocks * 64, 128 );
        c.coefficients.assign( m_progressive ? blocks * 64 : 0, 0 );
        c.started = true;
        return true;
    }

    bool scan( const Segment& s )
    {
        std::vector<Component*> parts;
        const size_t            count = s.size ? s.data[0] : 0;

        if( count < 1 || count > m_components.size() || s.size < 4 + 2 * count )
            return false;

        const uint8_t* tail = s.data + 1 + 2 * count;
        m_from = m_progressive ? tail[0] : 0;
        m_to = m_progressive ? tail[1] : 63;
        m_refine = m_progressive && tail[2] >> 4;
        m_shift = m_progressive ? tail[2] & 15 : 0;

        if( m_to > 63 || m_from > m_to || m_shift > 13 || ( m_progressive && ( m_from ? count > 1 : m_to > 0 ) ) )
            return false;

        for( size_t i = 0; i < count; ++i )
        {
            const uint8_t* p = s.data + 1 + 2 * i;
            auto           it = std::find_if( m_components.begin(), m_components.end(), [&]( Component& c )
                                    { return c.id == p[0] && std::find( parts.begin(), parts.end(), &c ) == parts.end(); } );

            if( it == m_components.end() || p[1] >> 4 > 3 || ( p[1] & 15 ) > 3 )
                return false;

            it->dcTable = p[1] >> 4;
            it->acTable = p[1] & 15;
            const bool dc = m_from == 0 && !m_refine, ac = m_to > 0;

            if( ( dc && !m_huffman[0][it->dcTable].valid ) || ( ac && !m_huffman[1][it->acTable].valid ) || !start( *it ) )
                return false;

            parts.push_back( &*it );
        }

        groups( parts );
        m_p = m_bits.Position();
        return true;
    }

    /// All blocks of a scan, as far as there is data for them.
    void groups( const std::vector<Component*>& aParts )
    {
        // a scan of one component has only the blocks with samples of the picture in them
        const bool one = aParts.size() == 1;
        const int  wide = one ? ( aParts[0]->width + 7 ) / 8 : m_groupsWide;
        const int  high = one ? ( aParts[0]->height + 7 ) / 8 : m_groupsHigh;
        bool       lost = false;
        restart( aParts, m_p );

        for( int y = 0, n = 0; y < high; ++y )
        {
            for( int x = 0; x < wide; ++x, ++n )
            {
                if( m_restart && n && n % m_restart == 0 )
                {
                    if( !toRestart( aParts ) )
                        return;

                    lost = false;
                }

                if( lost )
                    continue;

                for( Component* c : aParts )
                {
                    for( int i = 0; i < ( one ? 1 : c->h * c->v ); ++i )
                    {
                        if( m_visits-- == 0 )
                            return;

                        if( one )
                            block( *c, x, y );
                        else
                            block( *c, x * c->h + i % c->h, y * c->v + i / c->h );
                    }
                }

                lost = m_bits.Ended();

                if( lost && !m_restart )
                    return;
            }
        }
    }

    void restart( const std::vector<Component*>& aParts, const uint8_t* aFrom )
    {
        m_bits.Start( aFrom, m_end );
        m_endRun = 0;

        for( Component* c : aParts )
            c->predictor = 0;
    }

    /// Goes on behind the next restart marker; false when another marker comes first.
    bool toRestart( const std::vector<Component*>& aParts )
    {
        const uint8_t* p = m_bits.Position();

        while( m_end - p >= 2 && ( p[0] != 0xFF || p[1] == 0 || p[1] == 0xFF ) )
            ++p;

        if( m_end - p < 2 || !isRestart( p[1] ) )
            return false;

        restart( aParts, p + 2 );
        return true;
    }

    void block( Component& c, int aX, int aY )
    {
        const size_t at = (size_t) aY * c.blocksWide + aX;

        if( !m_progressive )
        {
            int16_t values[64] = {};
            sequential( c, values );
            toSamples( values, c.quant, c.samples.data() + c.Stride() * 8 * aY + 8 * (size_t) aX, c.Stride() );
            return;
        }

        int16_t* values = c.coefficients.data() + at * 64;

        if( m_from )
            m_refine ? refineAc( c, values ) : firstAc( c, values );
        else if( !m_refine )
            values[0] = (int16_t) ( nextDc( c ) * ( 1 << m_shift ) );
        else if( m_bits.Get( 1 ) )
            values[0] = (int16_t) ( values[0] | 1 << m_shift );
    }

    int nextDc( Component& c )
    {
        c.predictor = (int16_t) ( c.predictor + m_bits.Signed( m_bits.Symbol( m_huffman[0][c.dcTable] ) & 15 ) );
        return c.predictor;
    }

    void sequential( Component& c, int16_t* aBlock )
    {
        const Huffman& table = m_huffman[1][c.acTable];
        aBlock[0] = (int16_t) nextDc( c );

        for( int k = 1; k < 64; ++k )
        {
            const int symbol = m_bits.Symbol( table ), run = symbol >> 4, size = symbol & 15;

            if( !size && run != 15 )
                break;

            k += run;

            if( size )
            {
                const int value = m_bits.Signed( size );

                if( k < 64 )
                    aBlock[ZIGZAG[k]] = (int16_t) value;
            }
        }
    }

    /// The high bits of some coefficients; a run of blocks without any can be told at once.
    void firstAc( Component& c, int16_t* aBlock )
    {
        if( m_endRun )
        {
            --m_endRun;
            return;
        }

        for( int k = m_from; k <= m_to; ++k )
        {
            const int symbol = m_bits.Symbol( m_huffman[1][c.acTable] ), run = symbol >> 4, size = symbol & 15;

            if( !size && run != 15 )
            {
                m_endRun = ( 1 << run ) - 1 + m_bits.Get( run );
                break;
            }

            k += run;

            if( size )
            {
                const int value = m_bits.Signed( size );

                if( k <= m_to )
                    aBlock[ZIGZAG[k]] = (int16_t) ( value * ( 1 << m_shift ) );
            }
        }
    }

    /// One bit more of the coefficients that are not zero yet, and those that become so.
    void refineAc( Component& c, int16_t* aBlock )
    {
        const int bit = 1 << m_shift;
        int       k = m_from;

        auto more = [&]( int16_t& aValue )
        {
            if( m_bits.Get( 1 ) && !( aValue & bit ) )
                aValue = (int16_t) ( aValue + ( aValue < 0 ? -bit : bit ) );
        };

        for( ; !m_endRun && k <= m_to; ++k )
        {
            const int symbol = m_bits.Symbol( m_huffman[1][c.acTable] ), size = symbol & 15;
            int       run = symbol >> 4, value = 0;

            if( size )
            {
                value = m_bits.Get( 1 ) ? bit : -bit;
            }
            else if( run != 15 )
            {
                m_endRun = ( 1 << run ) + m_bits.Get( run );
                break;
            }

            for( ; k <= m_to; ++k )
            {
                int16_t& old = aBlock[ZIGZAG[k]];

                if( old )
                    more( old );
                else if( run-- == 0 )
                    break;
            }

            if( value && k <= m_to )
                aBlock[ZIGZAG[k]] = (int16_t) value;
        }

        if( m_endRun )
        {
            for( ; k <= m_to; ++k )
            {
                if( aBlock[ZIGZAG[k]] )
                    more( aBlock[ZIGZAG[k]] );
            }

            --m_endRun;
        }
    }

    /// The samples of a progressive component, or grey for one that no scan had.
    void finish( Component& c )
    {
        if( !c.started )
            c.samples.assign( (size_t) c.blocksWide * c.blocksHigh * 64, 128 );

        for( size_t i = 0; i < c.coefficients.size() / 64; ++i )
        {
            const size_t x = i % c.blocksWide, y = i / c.blocksWide;
            toSamples( c.coefficients.data() + i * 64, c.quant, c.samples.data() + c.Stride() * 8 * y + 8 * x, c.Stride() );
        }

        c.coefficients = std::vector<int16_t>();
    }

    /// One line of a component at the full size. Half as many samples are smoothed, 3/4 of the nearer one and 1/4 of
    /// the next; the halves are rounded up and down in turn.
    void fullLine( const Component& c, int y, uint8_t* aOut ) const
    {
        const bool     halfWide = c.h * 2 == m_maxH && c.width > 2, halfHigh = c.v * 2 == m_maxV;
        const int      row = y * c.v / m_maxV;
        const uint8_t* near = c.Line( row );
        const uint8_t* far = c.Line( y & 1 ? row + 1 : row - 1 );

        if( halfWide && ( halfHigh || c.v == m_maxV ) )
        {
            for( int x = 0; x < m_width; ++x )
            {
                const int i = x >> 1, j = std::clamp( x & 1 ? i + 1 : i - 1, 0, c.width - 1 );

                if( halfHigh )
                    aOut[x] = (uint8_t) ( ( 3 * ( 3 * near[i] + far[i] ) + 3 * near[j] + far[j] + ( x & 1 ? 7 : 8 ) ) >> 4 );
                else
                    aOut[x] = (uint8_t) ( ( 3 * near[i] + near[j] + ( x & 1 ? 2 : 1 ) ) >> 2 );
            }
        }
        else if( c.h == m_maxH && halfHigh )
        {
            for( int x = 0; x < m_width; ++x )
                aOut[x] = (uint8_t) ( ( 3 * near[x] + far[x] + ( y & 1 ? 2 : 1 ) ) >> 2 );
        }
        else
        {
            for( int x = 0; x < m_width; ++x )
                aOut[x] = near[x * c.h / m_maxH];
        }
    }

    /// Three components are RGB only when the file says so.
    bool isRgb() const
    {
        if( m_jfif )
            return false;

        return m_adobe >= 0 ? m_adobe == 0
                            : m_components[0].id == 'R' && m_components[1].id == 'G' && m_components[2].id == 'B';
    }

    void paint( Pixels& aOut ) const
    {
        const size_t         count = m_components.size();
        const bool           mixed = count == 3 ? !isRgb() : count == 4 && m_adobe == 2;
        std::vector<uint8_t> lines( count * m_width );
        aOut = Pixels();
        aOut.width = m_width;
        aOut.height = m_height;
        aOut.rgba.resize( (size_t) m_width * m_height * 4 );
        uint8_t* out = aOut.rgba.data();

        for( int y = 0; y < m_height; ++y )
        {
            for( size_t i = 0; i < count; ++i )
                fullLine( m_components[i], y, lines.data() + i * m_width );

            for( int x = 0; x < m_width; ++x, out += 4 )
            {
                const uint8_t* p = lines.data() + x;
                out[0] = out[1] = out[2] = p[0];
                out[3] = 255;

                if( count == 1 )
                    continue;

                out[1] = p[m_width];
                out[2] = p[2 * (size_t) m_width];

                if( mixed )
                {
                    const int l = p[0], b = out[1] - 128, r = out[2] - 128;
                    out[0] = clampByte( l + ( ( 91881 * r + 32768 ) >> 16 ) );
                    out[1] = clampByte( l + ( ( -22554 * b - 46802 * r + 32768 ) >> 16 ) );
                    out[2] = clampByte( l + ( ( 116130 * b + 32768 ) >> 16 ) );
                }

                // four inks are stored the other way round, as Adobe does: 255 = none
                for( int i = 0; count == 4 && i < 3; ++i )
                    out[i] = (uint8_t) ( ( ( mixed ? 255 - out[i] : out[i] ) * p[3 * (size_t) m_width] + 127 ) / 255 );
            }
        }
    }

    const uint8_t*         m_p;
    const uint8_t*         m_end;
    size_t                 m_size, m_maxPixels;
    int                    m_width = 0, m_height = 0, m_maxH = 1, m_maxV = 1;
    int                    m_groupsWide = 0, m_groupsHigh = 0;
    std::vector<Component> m_components;
    uint16_t               m_quant[4][64] = {};
    bool                   m_quantSet[4] = {};
    Huffman                m_huffman[2][4];
    bool                   m_jfif = false, m_progressive = false;
    int                    m_adobe = -1;   ///< the transform its marker tells, -1 = no marker
    int                    m_restart = 0;  ///< groups between two restart markers
    size_t                 m_visits = 0;   ///< blocks that may still be read, so that a made up file ends
    Bits                   m_bits;
    int                    m_from = 0, m_to = 63, m_shift = 0; ///< of the scan: coefficients and lowest bit
    bool                   m_refine = false;
    int                    m_endRun = 0;   ///< blocks that have nothing more in this scan
};
} // namespace


bool ReadJpeg( const uint8_t* aData, size_t aSize, Pixels& aOut, size_t aMaxPixels )
{
    JpegSize size;

    if( !ReadJpegSize( aData, aSize, size ) || !Decoder( aData, aSize, aMaxPixels ).Read( aOut ) )
        return false;

    aOut.pixelsPerMeter = size.densityUnit == 1 ? size.density / 0.0254 : size.densityUnit == 2 ? size.density * 100.0 : 0.0;
    return true;
}


bool ReadJpegSize( const uint8_t* aData, size_t aSize, JpegSize& aOut )
{
    const uint8_t* p = aData;
    Segment        segment;
    aOut = JpegSize();

    if( aSize < 4 || be16( p ) != 0xFFD8 )
        return false;

    while( nextSegment( p, aData + aSize, segment ) && segment.marker != 0xDA )
    {
        const int marker = segment.marker;

        if( isJfif( segment ) )
        {
            aOut.densityUnit = segment.data[7];
            aOut.density = be16( segment.data + 8 );
        }
        else if( marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC && segment.size >= 6 )
        {
            aOut.height = be16( segment.data + 1 );
            aOut.width = be16( segment.data + 3 );
        }
    }

    return aOut.width > 0 && aOut.height > 0;
}
} // namespace kp
