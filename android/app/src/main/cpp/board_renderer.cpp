/*
 * Netloom - PCB design for Android
 * Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
 */
#include "board_renderer.h"

#include "platform_log.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace
{

const char* const VERTEX_SHADER = R"(#version 300 es
precision highp float;
layout(location = 0) in vec2 aPosition;
uniform vec2 uScale;
uniform vec2 uOffset;
void main()
{
    gl_Position = vec4( aPosition * uScale + uOffset, 0.0, 1.0 );
}
)";

// premultiplied alpha
const char* const FRAGMENT_SHADER = R"(#version 300 es
precision highp float;
uniform vec4 uColor;
out vec4 oColor;
void main()
{
    oColor = vec4( uColor.rgb * uColor.a, uColor.a );
}
)";

/// KiCad's default ratsnest colour.
const float      RATSNEST_COLOR[4] = { 245.0f / 255, 1.0f, 213.0f / 255, 0.75f };
constexpr double PI = 3.14159265358979323846;

GLuint compileShader( GLenum aType, const char* aSource )
{
    GLuint shader = glCreateShader( aType );
    glShaderSource( shader, 1, &aSource, nullptr );
    glCompileShader( shader );

    GLint ok = 0;
    glGetShaderiv( shader, GL_COMPILE_STATUS, &ok );

    if( !ok )
    {
        char log[512] = "";
        glGetShaderInfoLog( shader, sizeof( log ), nullptr, log );
        LOG_ERROR( "shader: %s", log );
    }

    return shader;
}

void addTriangle( std::vector<float>& aOut, double ax, double ay, double bx, double by, double cx, double cy )
{
    const float v[6] = { (float) ax, (float) ay, (float) bx, (float) by, (float) cx, (float) cy };
    aOut.insert( aOut.end(), v, v + 6 );
}

void addSegment( std::vector<float>& aOut, double ax, double ay, double bx, double by, double aWidth )
{
    const double dx = bx - ax, dy = by - ay;
    const double len = std::hypot( dx, dy );

    if( len <= 0 )
        return;

    const double nx = -dy / len * aWidth / 2, ny = dx / len * aWidth / 2;
    addTriangle( aOut, ax + nx, ay + ny, ax - nx, ay - ny, bx - nx, by - ny );
    addTriangle( aOut, ax + nx, ay + ny, bx - nx, by - ny, bx + nx, by + ny );
}

void addDisc( std::vector<float>& aOut, double aX, double aY, double aRadius )
{
    const int segments = 24;

    for( int i = 0; i < segments; i++ )
    {
        const double a0 = 2 * PI * i / segments, a1 = 2 * PI * ( i + 1 ) / segments;
        addTriangle( aOut, aX, aY, aX + std::cos( a0 ) * aRadius, aY + std::sin( a0 ) * aRadius,
                     aX + std::cos( a1 ) * aRadius, aY + std::sin( a1 ) * aRadius );
    }
}

void addRing( std::vector<float>& aOut, double aX, double aY, double aRadius, double aWidth )
{
    const int    segments = 32;
    const double r0 = std::max( 0.0, aRadius - aWidth / 2 ), r1 = aRadius + aWidth / 2;

    for( int i = 0; i < segments; i++ )
    {
        const double a0 = 2 * PI * i / segments, a1 = 2 * PI * ( i + 1 ) / segments;
        const double c0 = std::cos( a0 ), s0 = std::sin( a0 ), c1 = std::cos( a1 ), s1 = std::sin( a1 );
        addTriangle( aOut, aX + c0 * r0, aY + s0 * r0, aX + c0 * r1, aY + s0 * r1, aX + c1 * r1, aY + s1 * r1 );
        addTriangle( aOut, aX + c0 * r0, aY + s0 * r0, aX + c1 * r1, aY + s1 * r1, aX + c1 * r0, aY + s1 * r0 );
    }
}

} // namespace


void BoardRenderer::setBoard( std::shared_ptr<kp_board> aBoard )
{
    std::shared_ptr<kp_board>   previous; // freed after the lock
    std::lock_guard<std::mutex> lock( m_mutex );

    previous = std::move( m_next.board );
    m_next.board = std::move( aBoard );
    m_next.hasHighlight = false;
    m_next.ranges.clear();
    m_next.offsetX = m_next.offsetY = 0;
    m_next.overlay.clear();
    m_next.boardSerial++;
    m_next.listSerial++;
    m_next.highlightSerial++;
}


void BoardRenderer::setView( std::vector<uint8_t> aVisibleSlots, uint32_t aHiddenKinds, bool aRatsnest, bool aFlipped )
{
    std::lock_guard<std::mutex> lock( m_mutex );
    m_next.visible = std::move( aVisibleSlots );
    m_next.hiddenKinds = aHiddenKinds;
    m_next.ratsnest = aRatsnest;
    m_next.flipped = aFlipped;
    m_next.listSerial++;
    m_next.highlightSerial++;
}


void BoardRenderer::updateRanges()
{
    m_next.ranges.clear();

    if( !m_next.hasHighlight || !m_next.board )
        return;

    for( const kp_item& item : m_next.items )
    {
        const int total = kp_board_item_ranges( m_next.board.get(), &item, m_next.wholeNet ? 1 : 0, nullptr, 0 );

        if( total <= 0 )
            continue;

        const size_t first = m_next.ranges.size();
        m_next.ranges.resize( first + static_cast<size_t>( total ) );
        kp_board_item_ranges( m_next.board.get(), &item, m_next.wholeNet ? 1 : 0, m_next.ranges.data() + first,
                              total );
    }
}


void BoardRenderer::setHighlight( const kp_item* aItems, int aCount, bool aWholeNet )
{
    std::lock_guard<std::mutex> lock( m_mutex );
    m_next.hasHighlight = aItems != nullptr && aCount > 0;
    m_next.items.assign( aItems, aItems + ( m_next.hasHighlight ? aCount : 0 ) );
    m_next.wholeNet = aWholeNet;
    m_next.highlightSerial++;
    updateRanges();
}


void BoardRenderer::setHighlightOffset( double aX, double aY )
{
    std::lock_guard<std::mutex> lock( m_mutex );
    m_next.offsetX = aX;
    m_next.offsetY = aY;
}


void BoardRenderer::setOverlay( std::vector<OverlayShape> aShapes )
{
    std::lock_guard<std::mutex> lock( m_mutex );
    m_next.overlay = std::move( aShapes );
}


void BoardRenderer::setMap( std::shared_ptr<const MapData> aMap )
{
    std::lock_guard<std::mutex> lock( m_mutex );
    m_next.map = std::move( aMap );
}


void BoardRenderer::surfaceCreated()
{
    // a new context: every name of the old one is gone
    const GLuint vs = compileShader( GL_VERTEX_SHADER, VERTEX_SHADER );
    const GLuint fs = compileShader( GL_FRAGMENT_SHADER, FRAGMENT_SHADER );
    m_program = glCreateProgram();
    glAttachShader( m_program, vs );
    glAttachShader( m_program, fs );
    glLinkProgram( m_program );
    glDeleteShader( vs );
    glDeleteShader( fs );
    m_uScale = glGetUniformLocation( m_program, "uScale" );
    m_uOffset = glGetUniformLocation( m_program, "uOffset" );
    m_uColor = glGetUniformLocation( m_program, "uColor" );

    GLuint buffers[7] = {};
    glGenBuffers( 7, buffers );
    m_vertexBuffer = buffers[0];
    m_indexBuffer = buffers[1];
    m_highlightBuffer = buffers[2];
    m_quadBuffer = buffers[3];
    m_ratsnestBuffer = buffers[4];
    m_streamBuffer = buffers[5];
    m_mapBuffer = buffers[6];
    m_mapInBuffer.reset();

    const float quad[8] = { -1, -1, 1, -1, -1, 1, 1, 1 };
    glBindBuffer( GL_ARRAY_BUFFER, m_quadBuffer );
    glBufferData( GL_ARRAY_BUFFER, sizeof( quad ), quad, GL_STATIC_DRAW );

    GLint samples = 0, stencil = 0;
    glGetIntegerv( GL_SAMPLES, &samples );
    glGetIntegerv( GL_STENCIL_BITS, &stencil );
    const char* glRenderer = reinterpret_cast<const char*>( glGetString( GL_RENDERER ) );
    const char* glVersion = reinterpret_cast<const char*>( glGetString( GL_VERSION ) );
    LOG_INFO( "GL: %s, %s, samples %d, stencil %d", glRenderer ? glRenderer : "?", glVersion ? glVersion : "?",
              samples, stencil );
    m_reload = true;
}


int BoardRenderer::sortKey( int aSlot ) const
{
    if( aSlot < 0 || aSlot >= (int) m_slots.size() )
        return 0;

    return m_now.flipped ? m_slots[aSlot].sort_back : m_slots[aSlot].sort_front;
}


bool BoardRenderer::slotShown( int aSlot ) const
{
    if( aSlot < 0 || aSlot >= (int) m_slots.size() )
        return false;

    auto visible = [&]( int s ) { return s >= 0 && s < (int) m_now.visible.size() && m_now.visible[s] != 0; };

    const kp_slot_info& slot = m_slots[aSlot];

    // a label slot follows its copper layer and the current view side
    if( slot.parent_slot >= 0 )
        return visible( slot.parent_slot ) && ( slot.view_side == 0 || slot.view_side == ( m_now.flipped ? -1 : 1 ) );

    return visible( aSlot );
}


void BoardRenderer::upload()
{
    m_slots.clear();
    m_groups.clear();
    m_hasMesh = false;
    m_uploadStatus = UPLOAD_OK;
    m_vertexMB = 0;
    m_indexMB = 0;
    m_ratsnestZoom = 0;
    m_ratsnestVertices = 0;

    const kp_board* board = m_now.board.get();

    if( !board )
        return;

    m_slots.resize( kp_board_slot_count( board ) );

    for( size_t i = 0; i < m_slots.size(); i++ )
        kp_board_slot_info( board, (int) i, &m_slots[i] );

    m_groups.resize( kp_board_group_count( board ) );

    for( size_t i = 0; i < m_groups.size(); i++ )
        kp_board_group( board, (int) i, &m_groups[i] );

    kp_board_background( board, m_background );

    size_t          floats = 0, indices = 0;
    const float*    vertexData = kp_board_vertices( board, &floats );
    const uint32_t* indexData = kp_board_indices( board, &indices );

    if( !vertexData || !indexData || floats == 0 || indices == 0 )
        return;

    const size_t maxSize = static_cast<size_t>( std::numeric_limits<GLsizeiptr>::max() );
    const bool   vertexOverflow = floats > maxSize / sizeof( float );
    const bool   indexOverflow = indices > maxSize / sizeof( uint32_t );
    const size_t vBytes = vertexOverflow ? maxSize : floats * sizeof( float );
    const size_t iBytes = indexOverflow ? maxSize : indices * sizeof( uint32_t );
    m_vertexMB = static_cast<int32_t>( ( vBytes + 1048575 ) / 1048576 );
    m_indexMB = static_cast<int32_t>( ( iBytes + 1048575 ) / 1048576 );

    if( vertexOverflow || indexOverflow )
    {
        m_uploadStatus = UPLOAD_TOO_LARGE;
        LOG_ERROR( "mesh too large for GL buffer: %d MB vertices, %d MB indices", m_vertexMB, m_indexMB );
        return;
    }

    while( glGetError() != GL_NO_ERROR )
    {
    }

    // The mesh stays in the core: the highlight reads it, and a lost GL context needs it again.
    glBindBuffer( GL_ARRAY_BUFFER, m_vertexBuffer );
    glBufferData( GL_ARRAY_BUFFER, static_cast<GLsizeiptr>( vBytes ), vertexData, GL_STATIC_DRAW );
    const GLenum vertexError = glGetError();
    GLenum       indexError = GL_NO_ERROR;

    if( vertexError == GL_NO_ERROR )
    {
        glBindBuffer( GL_ELEMENT_ARRAY_BUFFER, m_indexBuffer );
        glBufferData( GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>( iBytes ), indexData, GL_STATIC_DRAW );
        indexError = glGetError();
    }

    const GLenum error = vertexError != GL_NO_ERROR ? vertexError : indexError;
    m_hasMesh = error == GL_NO_ERROR;

    if( !m_hasMesh )
    {
        glBindBuffer( GL_ARRAY_BUFFER, m_vertexBuffer );
        glBufferData( GL_ARRAY_BUFFER, 0, nullptr, GL_STATIC_DRAW );
        glBindBuffer( GL_ELEMENT_ARRAY_BUFFER, m_indexBuffer );
        glBufferData( GL_ELEMENT_ARRAY_BUFFER, 0, nullptr, GL_STATIC_DRAW );

        while( glGetError() != GL_NO_ERROR )
        {
        }

        m_uploadStatus = UPLOAD_ALLOC_FAILED;
        LOG_ERROR( "mesh upload failed: 0x%x (%d MB vertices, %d MB indices)", error, m_vertexMB, m_indexMB );
    }
}


void BoardRenderer::rebuildDrawList()
{
    m_drawList.clear();

    std::vector<size_t> order( m_groups.size() );

    for( size_t i = 0; i < order.size(); i++ )
        order[i] = i;

    std::stable_sort( order.begin(), order.end(), [&]( size_t a, size_t b )
                      { return sortKey( m_groups[a].slot ) < sortKey( m_groups[b].slot ); } );

    for( size_t i : order )
    {
        const kp_group& g = m_groups[i];

        if( !slotShown( g.slot ) || g.index_count == 0 || ( m_now.hiddenKinds >> g.kind & 1 ) )
            continue;

        m_drawList.push_back( { g.slot % 255 + 1, (int) i, { g.r, g.g, g.b, g.a },
                                (size_t) g.index_start * sizeof( uint32_t ), (int) g.index_count, g.min_zoom } );
    }
}


void BoardRenderer::rebuildHighlight()
{
    m_highlightList.clear();

    const kp_board* board = m_now.board.get();

    if( !board || !m_now.hasHighlight || m_now.ranges.empty() )
        return;

    size_t          available = 0;
    const uint32_t* source = kp_board_indices( board, &available );

    if( !source )
        return;

    std::vector<kp_range> ranges;

    for( const kp_range& r : m_now.ranges )
    {
        if( slotShown( r.slot ) && !( m_now.hiddenKinds >> r.kind & 1 ) )
            ranges.push_back( r );
    }

    // schematics: in drawing order within a layer, so outlines stay on top of fills
    const bool schematic = kp_board_kind( board ) == KP_KIND_SCHEMATIC;

    std::stable_sort( ranges.begin(), ranges.end(),
                      [&]( const kp_range& a, const kp_range& b )
                      {
                          const int ka = sortKey( a.slot ), kb = sortKey( b.slot );

                          if( ka != kb )
                              return ka < kb;

                          return schematic && a.index_start < b.index_start;
                      } );

    // colour of the draw group an index range belongs to (groups are in index order)
    auto groupAt = [&]( uint32_t aIndex ) -> const kp_group*
    {
        auto it = std::upper_bound( m_groups.begin(), m_groups.end(), aIndex,
                                    []( uint32_t i, const kp_group& g ) { return i < g.index_start; } );

        if( it == m_groups.begin() )
            return nullptr;

        --it;
        return aIndex < it->index_start + it->index_count ? &*it : nullptr;
    };

    std::vector<uint32_t> indices;
    int                   runSlot = -1;
    size_t                runStart = 0;
    const kp_group*       runGroup = nullptr;

    auto closeRun = [&]()
    {
        if( runSlot < 0 || indices.size() <= runStart )
            return;

        DrawItem item = { runSlot % 255 + 1, -1, { 0, 0, 0, 1 }, runStart * sizeof( uint32_t ),
                          (int) ( indices.size() - runStart ), 0 };

        if( runGroup )
        {
            // schematics: the item in its own colours over the faded sheet
            item.color[0] = runGroup->r * 0.85f;
            item.color[1] = runGroup->g * 0.85f;
            item.color[2] = runGroup->b * 0.85f;
            item.color[3] = std::max( runGroup->a, 0.9f );
        }
        else
        {
            const kp_slot_info& s = m_slots[runSlot];
            const float         mix = 0.45f;
            item.color[0] = s.r + ( 1 - s.r ) * mix;
            item.color[1] = s.g + ( 1 - s.g ) * mix;
            item.color[2] = s.b + ( 1 - s.b ) * mix;
            item.color[3] = std::max( s.a, 0.85f );
        }

        m_highlightList.push_back( item );
    };

    for( const kp_range& r : ranges )
    {
        if( r.index_count == 0 || (size_t) r.index_start + r.index_count > available )
            continue;

        const kp_group* group = schematic ? groupAt( r.index_start ) : nullptr;

        if( r.slot != runSlot || group != runGroup )
        {
            closeRun();
            runSlot = r.slot;
            runStart = indices.size();
            runGroup = group;
        }

        indices.insert( indices.end(), source + r.index_start, source + r.index_start + r.index_count );
    }

    closeRun();

    if( indices.empty() )
        return;

    glBindBuffer( GL_ELEMENT_ARRAY_BUFFER, m_highlightBuffer );
    glBufferData( GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr) ( indices.size() * sizeof( uint32_t ) ), indices.data(),
                  GL_STATIC_DRAW );
}


void BoardRenderer::rebuildRatsnest( const FrameView& aView )
{
    if( m_ratsnestZoom > 0 && std::fabs( std::log( aView.zoom / m_ratsnestZoom ) ) < 0.15 )
        return;

    m_ratsnestZoom = aView.zoom;
    m_ratsnestVertices = 0;

    size_t       count = 0;
    const float* wires = kp_board_airwires( m_now.board.get(), &count );

    if( !wires || count < 4 )
        return;

    const double       width = 1.3 * aView.density / aView.zoom;
    std::vector<float> verts;
    verts.reserve( count * 3 );

    for( size_t i = 0; i + 3 < count; i += 4 )
        addSegment( verts, wires[i], wires[i + 1], wires[i + 2], wires[i + 3], width );

    glBindBuffer( GL_ARRAY_BUFFER, m_ratsnestBuffer );
    glBufferData( GL_ARRAY_BUFFER, (GLsizeiptr) ( verts.size() * sizeof( float ) ), verts.data(), GL_STATIC_DRAW );
    m_ratsnestVertices = (int) ( verts.size() / 2 );
}


void BoardRenderer::setUniforms( double aSx, double aSy, double aOx, double aOy, const float* aColor )
{
    glUniform2f( m_uScale, (float) aSx, (float) aSy );
    glUniform2f( m_uOffset, (float) aOx, (float) aOy );
    glUniform4fv( m_uColor, 1, aColor );
}


void BoardRenderer::drawVertices( const std::vector<float>& aVerts, const float* aColor )
{
    if( aVerts.empty() )
        return;

    glBindBuffer( GL_ARRAY_BUFFER, m_streamBuffer );
    glBufferData( GL_ARRAY_BUFFER, (GLsizeiptr) ( aVerts.size() * sizeof( float ) ), aVerts.data(), GL_STREAM_DRAW );
    glVertexAttribPointer( 0, 2, GL_FLOAT, GL_FALSE, 0, nullptr );
    glUniform4fv( m_uColor, 1, aColor );
    glDrawArrays( GL_TRIANGLES, 0, (GLsizei) ( aVerts.size() / 2 ) );
}


void BoardRenderer::drawMap( double aSx, double aSy, double aOx, double aOy )
{
    const float dim[4] = { m_background[0], m_background[1], m_background[2], 0.72f };
    glBindBuffer( GL_ARRAY_BUFFER, m_quadBuffer );
    glVertexAttribPointer( 0, 2, GL_FLOAT, GL_FALSE, 0, nullptr );
    setUniforms( 1, 1, 0, 0, dim );
    glDrawArrays( GL_TRIANGLE_STRIP, 0, 4 );

    glBindBuffer( GL_ARRAY_BUFFER, m_mapBuffer );

    if( m_mapInBuffer != m_now.map )
    {
        const std::vector<float>& points = m_now.map->points;
        glBufferData( GL_ARRAY_BUFFER, (GLsizeiptr) ( points.size() * sizeof( float ) ), points.data(), GL_STATIC_DRAW );
        m_mapInBuffer = m_now.map;
    }

    glVertexAttribPointer( 0, 2, GL_FLOAT, GL_FALSE, 0, nullptr );
    GLint first = 0;

    for( const MapData::Step& step : m_now.map->steps )
    {
        setUniforms( aSx, aSy, aOx, aOy, step.color );
        glDrawArrays( GL_TRIANGLES, first, step.count );
        first += step.count;
    }
}


void BoardRenderer::drawOverlay( const FrameView& aView )
{
    std::vector<float> verts;
    const float*       color = nullptr;
    const double       dp = aView.density / aView.zoom;

    for( const OverlayShape& s : m_now.overlay )
    {
        if( color && !std::equal( color, color + 4, s.color ) )
        {
            drawVertices( verts, color );
            verts.clear();
        }

        color = s.color;
        const double unit = s.inDp ? dp : 1.0;

        switch( s.type )
        {
        case OverlayShape::SEGMENT:
        {
            const double w = s.inDp ? s.width * dp : std::max( s.width, s.extra * dp );
            addSegment( verts, s.ax, s.ay, s.bx, s.by, w );

            // round ends for real tracks
            if( !s.inDp )
            {
                addDisc( verts, s.ax, s.ay, w / 2 );
                addDisc( verts, s.bx, s.by, w / 2 );
            }

            break;
        }

        case OverlayShape::DISC: addDisc( verts, s.ax, s.ay, s.width * unit ); break;
        case OverlayShape::RING: addRing( verts, s.ax, s.ay, s.width * unit, s.extra * dp ); break;

        case OverlayShape::DIAMOND:
        {
            const double r = s.width * unit;
            addTriangle( verts, s.ax - r, s.ay, s.ax, s.ay - r, s.ax + r, s.ay );
            addTriangle( verts, s.ax - r, s.ay, s.ax + r, s.ay, s.ax, s.ay + r );
            break;
        }

        default: break;
        }
    }

    if( color )
        drawVertices( verts, color );
}


void BoardRenderer::lastUploadSizesMB( int32_t& aVertexMB, int32_t& aIndexMB ) const
{
    aVertexMB = m_vertexMB;
    aIndexMB = m_indexMB;
}


int BoardRenderer::draw( const FrameView& aView )
{
    std::shared_ptr<kp_board> previous; // freed at the end of the frame, not under the lock
    bool                      newBoard = false, newList = false, newHighlight = false;

    {
        std::lock_guard<std::mutex> lock( m_mutex );
        newBoard = m_reload || m_next.boardSerial != m_now.boardSerial;
        newList = newBoard || m_next.listSerial != m_now.listSerial;
        newHighlight = newBoard || m_next.highlightSerial != m_now.highlightSerial;
        previous = m_now.board;
        m_now = m_next;
    }

    m_reload = false;

    if( newBoard )
        upload();

    if( newList )
        rebuildDrawList();

    if( newHighlight )
        rebuildHighlight();

    glViewport( 0, 0, aView.width, aView.height );
    glDisable( GL_DEPTH_TEST );
    glDisable( GL_CULL_FACE );
    glDisable( GL_SCISSOR_TEST );
    glColorMask( GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE );
    glStencilMask( 0xFF );
    glClearColor( m_background[0], m_background[1], m_background[2], 1 );
    glClearStencil( 0 );
    glClear( GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT );

    int reportError = UPLOAD_OK;

    if( m_uploadStatus != UPLOAD_OK && m_errorReportedSerial != m_now.boardSerial )
    {
        m_errorReportedSerial = m_now.boardSerial;
        reportError = m_uploadStatus;
    }

    if( !m_now.board || !m_hasMesh || aView.width <= 0 || aView.height <= 0 || aView.zoom <= 0 )
        return reportError;

    const double sx = aView.zoom / ( aView.width / 2.0 ) * ( m_now.flipped ? -1 : 1 );
    const double sy = -aView.zoom / ( aView.height / 2.0 );
    const double ox = -aView.centerX * sx, oy = -aView.centerY * sy;
    // label sizes were chosen on an iPad: compare at two pixels per dp
    const double labelZoom = aView.zoom * 2 / aView.density;

    glUseProgram( m_program );
    glEnableVertexAttribArray( 0 );
    glEnable( GL_BLEND );
    glBlendFunc( GL_ONE, GL_ONE_MINUS_SRC_ALPHA );
    glEnable( GL_STENCIL_TEST );

    auto drawItems = [&]( const std::vector<DrawItem>& aItems, GLuint aIndexBuffer, double aOx, double aOy )
    {
        glBindBuffer( GL_ARRAY_BUFFER, m_vertexBuffer );
        glVertexAttribPointer( 0, 2, GL_FLOAT, GL_FALSE, 0, nullptr );
        glBindBuffer( GL_ELEMENT_ARRAY_BUFFER, aIndexBuffer );
        glStencilOp( GL_KEEP, GL_KEEP, GL_REPLACE ); // paint each pixel once per slot

        for( const DrawItem& item : aItems )
        {
            if( labelZoom < item.minZoom )
                continue;

            if( item.group < 0 )
            {
                m_runs.assign( { (uint32_t) ( item.indexOffset / sizeof( uint32_t ) ), (uint32_t) item.indexCount } );
            }
            else
            {
                // only what is on the screen, with a pixel to spare
                const kp_board* board = m_now.board.get();
                const double    w = ( aView.width / 2.0 + 1 ) / aView.zoom, h = ( aView.height / 2.0 + 1 ) / aView.zoom;
                const double    x = aView.centerX, y = aView.centerY;
                int             runs = 0;

                m_runs.resize( std::max<size_t>( m_runs.capacity(), 64 ) );

                while( ( runs = kp_board_group_runs( board, item.group, x - w, y - h, x + w, y + h, aView.zoom, m_runs.data(),
                                                     (int32_t) ( m_runs.size() / 2 ) ) ) > (int) ( m_runs.size() / 2 ) )
                    m_runs.resize( 2 * (size_t) runs );

                m_runs.resize( 2 * (size_t) runs );
            }

            if( m_runs.empty() )
                continue;

            glStencilFunc( GL_NOTEQUAL, item.stencilRef, 0xFF );
            setUniforms( sx, sy, aOx, aOy, item.color );

            for( size_t k = 0; k + 1 < m_runs.size(); k += 2 )
                glDrawElements( GL_TRIANGLES, (GLsizei) m_runs[k + 1], GL_UNSIGNED_INT,
                                reinterpret_cast<const void*>( (size_t) m_runs[k] * sizeof( uint32_t ) ) );
        }
    };

    drawItems( m_drawList, m_indexBuffer, ox, oy );

    // dim everything, then redraw the selection brighter
    if( !m_highlightList.empty() )
    {
        const bool  schematic = kp_board_kind( m_now.board.get() ) == KP_KIND_SCHEMATIC;
        const float dim[4] = { m_background[0], m_background[1], m_background[2], schematic ? 0.7f : 0.62f };
        glStencilFunc( GL_ALWAYS, 0, 0xFF );
        glStencilOp( GL_KEEP, GL_KEEP, GL_REPLACE );
        glBindBuffer( GL_ARRAY_BUFFER, m_quadBuffer );
        glVertexAttribPointer( 0, 2, GL_FLOAT, GL_FALSE, 0, nullptr );
        setUniforms( 1, 1, 0, 0, dim );
        glDrawArrays( GL_TRIANGLE_STRIP, 0, 4 );

        // a dragged footprint is drawn where it will land
        drawItems( m_highlightList, m_highlightBuffer, ox + m_now.offsetX * sx, oy + m_now.offsetY * sy );
    }

    glStencilFunc( GL_ALWAYS, 0, 0xFF );
    glStencilOp( GL_KEEP, GL_KEEP, GL_KEEP );

    if( m_now.map )
        drawMap( sx, sy, ox, oy );

    if( m_now.ratsnest )
    {
        rebuildRatsnest( aView );

        if( m_ratsnestVertices > 0 )
        {
            glBindBuffer( GL_ARRAY_BUFFER, m_ratsnestBuffer );
            glVertexAttribPointer( 0, 2, GL_FLOAT, GL_FALSE, 0, nullptr );
            setUniforms( sx, sy, ox, oy, RATSNEST_COLOR );
            glDrawArrays( GL_TRIANGLES, 0, m_ratsnestVertices );
        }
    }

    if( !m_now.overlay.empty() )
    {
        const float white[4] = { 1, 1, 1, 1 };
        setUniforms( sx, sy, ox, oy, white );
        drawOverlay( aView );
    }

    return reportError;
}
