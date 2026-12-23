// Netloom - PCB design for iPad
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

#include "image_tiles.h"

#include <algorithm>
#include <unordered_map>

namespace kp
{
namespace
{
constexpr uint16_t CLEAR = 0xFFFF;

using Rgba = std::array<uint8_t, 4>;

uint32_t keyOf( const Rgba& c )
{
    return (uint32_t) c[0] << 24 | (uint32_t) c[1] << 16 | (uint32_t) c[2] << 8 | c[3];
}

/// Five steps of transparency are enough for the soft edge of a logo.
uint8_t alphaStep( uint8_t a )
{
    return (uint8_t) std::min( 255, ( a + 32 ) / 64 * 64 );
}

Rgba pixel( const Pixels& aImage, size_t i )
{
    const uint8_t* p = aImage.rgba.data() + i * 4;
    return { p[0], p[1], p[2], alphaStep( p[3] ) };
}

/// Half the size; colours are weighted by how opaque they are, or the edge of a logo gets the colour of
/// what cannot be seen beside it.
Pixels halved( const Pixels& aImage )
{
    Pixels out;
    out.width = ( aImage.width + 1 ) / 2;
    out.height = ( aImage.height + 1 ) / 2;
    out.rgba.resize( (size_t) out.width * (size_t) out.height * 4 );

    for( int y = 0; y < out.height; ++y )
    {
        for( int x = 0; x < out.width; ++x )
        {
            int sum[3] = { 0, 0, 0 }, alpha = 0, n = 0;

            for( int sy = 2 * y; sy < std::min( 2 * y + 2, aImage.height ); ++sy )
            {
                for( int sx = 2 * x; sx < std::min( 2 * x + 2, aImage.width ); ++sx, ++n )
                {
                    const uint8_t* p = aImage.rgba.data() + ( (size_t) sy * (size_t) aImage.width + (size_t) sx ) * 4;

                    for( int k = 0; k < 3; ++k )
                        sum[k] += p[k] * p[3];

                    alpha += p[3];
                }
            }

            uint8_t* o = out.rgba.data() + ( (size_t) y * (size_t) out.width + (size_t) x ) * 4;

            for( int k = 0; k < 3; ++k )
                o[k] = alpha ? (uint8_t) ( ( sum[k] + alpha / 2 ) / alpha ) : 0;

            o[3] = (uint8_t) ( alpha / n );
        }
    }

    return out;
}

struct Counted
{
    Rgba   color;
    size_t count;
};

/// Median cut: the box of colours with the most to lose is divided until there are enough boxes.
void reduceColors( std::vector<Counted>& aColors, size_t aMax, std::vector<Rgba>& aPalette,
                   std::unordered_map<uint32_t, uint16_t>& aIndex )
{
    struct Box
    {
        size_t from, to;
        int    axis;
        double loss;
    };

    auto measured = [&]( size_t from, size_t to )
    {
        Box b { from, to, 0, 0.0 };

        for( int k = 0; k < 4; ++k )
        {
            double n = 0, sum = 0, squares = 0;

            for( size_t i = from; i < to; ++i )
            {
                double v = aColors[i].color[(size_t) k], w = (double) aColors[i].count;
                n += w;
                sum += w * v;
                squares += w * v * v;
            }

            double loss = squares - sum * sum / n;

            if( loss > b.loss )
            {
                b.loss = loss;
                b.axis = k;
            }
        }

        return b;
    };

    std::vector<Box> boxes = { measured( 0, aColors.size() ) };

    while( boxes.size() < aMax )
    {
        auto worst = std::max_element( boxes.begin(), boxes.end(),
                                       []( const Box& a, const Box& b ) { return a.loss < b.loss; } );

        if( worst->loss <= 0.0 )
            break;

        Box    b = *worst;
        size_t axis = (size_t) b.axis;
        std::sort( aColors.begin() + (long) b.from, aColors.begin() + (long) b.to,
                   [&]( const Counted& p, const Counted& q )
                   { return p.color[axis] != q.color[axis] ? p.color[axis] < q.color[axis] : p.color < q.color; } );

        // divided at the mean: at the median a small coloured part of a white picture would never get a box
        double n = 0, sum = 0;

        for( size_t i = b.from; i < b.to; ++i )
        {
            n += (double) aColors[i].count;
            sum += (double) aColors[i].count * aColors[i].color[axis];
        }

        size_t cut = b.from + 1;

        while( cut < b.to - 1 && aColors[cut].color[axis] <= sum / n )
            ++cut;

        *worst = measured( b.from, cut );
        boxes.push_back( measured( cut, b.to ) );
    }

    for( const Box& b : boxes )
    {
        double n = 0, sum[4] = { 0, 0, 0, 0 };

        for( size_t i = b.from; i < b.to; ++i )
        {
            n += (double) aColors[i].count;

            for( size_t k = 0; k < 4; ++k )
                sum[k] += (double) aColors[i].count * aColors[i].color[k];

            aIndex[keyOf( aColors[i].color )] = (uint16_t) aPalette.size();
        }

        Rgba mean;

        for( size_t k = 0; k < 4; ++k )
            mean[k] = (uint8_t) ( sum[k] / n + 0.5 );

        aPalette.push_back( mean );
    }
}

/// False when there are more than aMaxTiles.
bool tile( const Pixels& aImage, size_t aMaxTiles, size_t aMaxColors, ImageTiles& aOut )
{
    const size_t                         w = (size_t) aImage.width, h = (size_t) aImage.height;
    std::unordered_map<uint32_t, size_t> counts;

    for( size_t i = 0; i < w * h; ++i )
    {
        Rgba c = pixel( aImage, i );

        if( c[3] )
            ++counts[keyOf( c )];
    }

    std::vector<Counted> colors;
    colors.reserve( counts.size() );

    for( const auto& [k, n] : counts )
        colors.push_back( { { (uint8_t) ( k >> 24 ), (uint8_t) ( k >> 16 ), (uint8_t) ( k >> 8 ), (uint8_t) k }, n } );

    // the map has no order of its own, the same picture has to give the same tiles everywhere
    std::sort( colors.begin(), colors.end(), []( const Counted& a, const Counted& b ) { return a.color < b.color; } );

    aOut = {};
    aOut.width = aImage.width;
    aOut.height = aImage.height;
    std::unordered_map<uint32_t, uint16_t> index;

    if( colors.size() <= aMaxColors )
    {
        for( const Counted& c : colors )
        {
            index[keyOf( c.color )] = (uint16_t) aOut.palette.size();
            aOut.palette.push_back( c.color );
        }
    }
    else
    {
        reduceColors( colors, aMaxColors, aOut.palette, index );
    }

    // runs of a line; one like the run above it makes that one longer
    std::vector<size_t>   above, here;
    std::vector<uint16_t> line( w );

    for( size_t y = 0; y < h; ++y )
    {
        for( size_t x = 0; x < w; ++x )
        {
            Rgba c = pixel( aImage, y * w + x );
            line[x] = c[3] ? index[keyOf( c )] : CLEAR;
        }

        here.clear();
        size_t next = 0;

        for( size_t x = 0; x < w; )
        {
            size_t end = x + 1;

            while( end < w && line[end] == line[x] )
                ++end;

            if( line[x] != CLEAR )
            {
                while( next < above.size() && aOut.tiles[above[next]].x0 < (int) x )
                    ++next;

                ImageTile* up = next < above.size() ? &aOut.tiles[above[next]] : nullptr;

                if( up && up->x0 == (int) x && up->x1 == (int) end && up->color == line[x] )
                {
                    up->y1 = (int) y + 1;
                    here.push_back( above[next] );
                }
                else
                {
                    if( aOut.tiles.size() == aMaxTiles )
                        return false;

                    here.push_back( aOut.tiles.size() );
                    aOut.tiles.push_back( { (int) x, (int) y, (int) end, (int) y + 1, line[x] } );
                }
            }

            x = end;
        }

        above.swap( here );
    }

    return true;
}
} // namespace

ImageTiles TileImage( Pixels aImage, size_t aMaxTiles, size_t aMaxColors )
{
    ImageTiles out;

    if( aImage.width <= 0 || aImage.height <= 0 || aMaxTiles == 0 || aMaxColors == 0 )
        return out;

    aMaxColors = std::min<size_t>( aMaxColors, CLEAR - 1 );

    // one pixel takes one tile, so this comes to an end
    while( !tile( aImage, aMaxTiles, aMaxColors, out ) )
        aImage = halved( aImage );

    return out;
}
} // namespace kp
