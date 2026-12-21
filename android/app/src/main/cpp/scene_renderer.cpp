/*
 * Netloom - PCB design for Android
 * Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
 */
#include "scene_renderer.h"

#include "platform_log.h"

#include <algorithm>
#include <cstddef>
#include <string>

namespace
{

const char* const HEADER = "#version 300 es\nprecision highp float;\nprecision highp int;\n";

/// Two-sided light as in core/src/camera3d.h (Light3D): ambient, a key light, the viewer, a highlight.
const char* const LIGHT = R"(
uniform vec3 uEye;
uniform vec3 uKey;
uniform vec4 uLevels; // ambient, key, head, gloss
uniform float uShininess;
vec3 lit( vec3 color, vec3 normal, vec3 world )
{
    vec3  v = normalize( uEye - world );
    float l = length( normal );
    vec3  n = l > 1e-4 ? normal / l : v;
    n = dot( n, v ) < 0.0 ? -n : n;
    float shade = uLevels.x + uLevels.y * max( dot( n, uKey ), 0.0 ) + uLevels.z * dot( n, v );
    float shine = uLevels.w * pow( max( dot( n, normalize( uKey + v ) ), 0.0 ), uShininess );
    return min( color * shade + shine, vec3( 1.0 ) );
}
)";

// the board's own frame has Y down
const char* const FLAT_VERTEX = R"(
layout(location = 0) in vec2 aPosition;
uniform mat4 uViewProjection;
uniform float uZ;
out vec3 vWorld;
void main()
{
    vWorld = vec3( aPosition.x, -aPosition.y, uZ );
    gl_Position = uViewProjection * vec4( vWorld, 1.0 );
}
)";

const char* const FLAT_FRAGMENT = R"(
in vec3 vWorld;
uniform vec3 uColor;
out vec4 oColor;
void main()
{
    oColor = vec4( lit( uColor, vec3( 0.0, 0.0, 1.0 ), vWorld ), 1.0 );
}
)";

const char* const SOLID_VERTEX = R"(
layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec4 aColor;
layout(location = 3) in vec4 aRow0;
layout(location = 4) in vec4 aRow1;
layout(location = 5) in vec4 aRow2;
layout(location = 6) in float aTint;
uniform mat4 uViewProjection;
out vec3 vWorld;
out vec3 vNormal;
out vec4 vColor;
void main()
{
    vec4 p = vec4( aPosition, 1.0 );
    vWorld = vec3( dot( aRow0, p ), dot( aRow1, p ), dot( aRow2, p ) );
    vNormal = vec3( dot( aRow0.xyz, aNormal ), dot( aRow1.xyz, aNormal ), dot( aRow2.xyz, aNormal ) );
    // a selected part leans to the selection colour
    vColor = vec4( mix( aColor.rgb, vec3( 1.0, 0.55, 0.12 ), aTint * 0.7 ), max( aColor.a, aTint ) );
    gl_Position = uViewProjection * vec4( vWorld, 1.0 );
}
)";

const char* const SOLID_FRAGMENT = R"(
in vec3 vWorld;
in vec3 vNormal;
in vec4 vColor;
out vec4 oColor;
void main()
{
    oColor = vec4( lit( vColor.rgb, vNormal, vWorld ) * vColor.a, vColor.a );
}
)";

// one triangle over the whole surface, darker at the top
const char* const BACK_VERTEX = R"(
out float vDown;
void main()
{
    vec2 p = vec2( gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0 );
    vDown = 0.5 - p.y * 0.5;
    gl_Position = vec4( p, 0.0, 1.0 );
}
)";

const char* const BACK_FRAGMENT = R"(
in float vDown;
out vec4 oColor;
void main()
{
    oColor = vec4( mix( vec3( 0.16, 0.18, 0.23 ), vec3( 0.26, 0.29, 0.35 ), vDown ), 1.0 );
}
)";


GLuint compile( GLenum aType, const std::string& aSource )
{
    GLuint      shader = glCreateShader( aType );
    const char* text = aSource.c_str();
    glShaderSource( shader, 1, &text, nullptr );
    glCompileShader( shader );

    GLint ok = 0;
    glGetShaderiv( shader, GL_COMPILE_STATUS, &ok );

    if( !ok )
    {
        char log[1024] = "";
        glGetShaderInfoLog( shader, sizeof( log ), nullptr, log );
        LOG_ERROR( "3D shader: %s", log );
    }

    return shader;
}


GLuint link( const std::string& aVertex, const std::string& aFragment )
{
    GLuint program = glCreateProgram();
    GLuint vertex = compile( GL_VERTEX_SHADER, HEADER + aVertex );
    GLuint fragment = compile( GL_FRAGMENT_SHADER, HEADER + aFragment );
    glAttachShader( program, vertex );
    glAttachShader( program, fragment );
    glLinkProgram( program );
    glDeleteShader( vertex );
    glDeleteShader( fragment );

    GLint ok = 0;
    glGetProgramiv( program, GL_LINK_STATUS, &ok );

    if( !ok )
    {
        char log[1024] = "";
        glGetProgramInfoLog( program, sizeof( log ), nullptr, log );
        LOG_ERROR( "3D program: %s", log );
    }

    return program;
}


void setFrame( GLuint aProgram, const kp_frame3d& aFrame )
{
    glUseProgram( aProgram );
    glUniformMatrix4fv( glGetUniformLocation( aProgram, "uViewProjection" ), 1, GL_FALSE, aFrame.view_projection );
    glUniform3fv( glGetUniformLocation( aProgram, "uEye" ), 1, aFrame.eye );
    glUniform3fv( glGetUniformLocation( aProgram, "uKey" ), 1, aFrame.key_light );
    glUniform4f( glGetUniformLocation( aProgram, "uLevels" ), aFrame.ambient, aFrame.key, aFrame.head, aFrame.gloss );
    glUniform1f( glGetUniformLocation( aProgram, "uShininess" ), aFrame.shininess );
}

} // namespace


void SceneRenderer::setScene( std::shared_ptr<const kp_scene3d> aScene )
{
    std::lock_guard<std::mutex> lock( m_mutex );
    m_next = std::move( aScene );
    m_changed = true;
}


void SceneRenderer::setSelected( std::vector<int32_t> aFootprints )
{
    std::lock_guard<std::mutex> lock( m_mutex );
    m_nextSelected = std::move( aFootprints );
    m_selectedChanged = true;
}


/// One float per instance: 1 for the parts of selected footprints (GL thread).
void SceneRenderer::uploadTints()
{
    std::vector<float> tints( std::max<size_t>( m_instanceFootprints.size(), 1 ), 0.0f );

    for( size_t i = 0; i < m_instanceFootprints.size(); i++ )
    {
        const int32_t fp = m_instanceFootprints[i];

        if( fp >= 0 && std::find( m_selected.begin(), m_selected.end(), fp ) != m_selected.end() )
            tints[i] = 1.0f;
    }

    glBindBuffer( GL_ARRAY_BUFFER, m_tints );
    glBufferData( GL_ARRAY_BUFFER, static_cast<GLsizeiptr>( tints.size() * sizeof( float ) ), tints.data(),
                  GL_DYNAMIC_DRAW );
}


void SceneRenderer::surfaceCreated()
{
    // a new context: the names of the old one are gone
    m_flatProgram = link( FLAT_VERTEX, std::string( LIGHT ) + FLAT_FRAGMENT );
    m_solidProgram = link( SOLID_VERTEX, std::string( LIGHT ) + SOLID_FRAGMENT );
    m_backProgram = link( BACK_VERTEX, BACK_FRAGMENT );

    GLuint buffers[6];
    glGenBuffers( 6, buffers );
    m_flatVertices = buffers[0];
    m_flatIndices = buffers[1];
    m_solidVertices = buffers[2];
    m_solidIndices = buffers[3];
    m_instances = buffers[4];
    m_tints = buffers[5];

    GLuint arrays[3];
    glGenVertexArrays( 3, arrays );
    m_flatVao = arrays[0];
    m_solidVao = arrays[1];
    m_emptyVao = arrays[2];

    glBindVertexArray( m_flatVao );
    glBindBuffer( GL_ARRAY_BUFFER, m_flatVertices );
    glBindBuffer( GL_ELEMENT_ARRAY_BUFFER, m_flatIndices );
    glEnableVertexAttribArray( 0 );
    glVertexAttribPointer( 0, 2, GL_FLOAT, GL_FALSE, 0, nullptr );

    glBindVertexArray( m_solidVao );
    glBindBuffer( GL_ARRAY_BUFFER, m_solidVertices );
    glBindBuffer( GL_ELEMENT_ARRAY_BUFFER, m_solidIndices );

    const GLsizei stride = sizeof( kp_vertex3 );
    glEnableVertexAttribArray( 0 );
    glVertexAttribPointer( 0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>( offsetof( kp_vertex3, x ) ) );
    glEnableVertexAttribArray( 1 );
    glVertexAttribPointer( 1, 3, GL_BYTE, GL_TRUE, stride, reinterpret_cast<const void*>( offsetof( kp_vertex3, nx ) ) );
    glEnableVertexAttribArray( 2 );
    glVertexAttribPointer( 2, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, reinterpret_cast<const void*>( offsetof( kp_vertex3, r ) ) );

    for( GLuint row = 3; row < 7; row++ )
    {
        glEnableVertexAttribArray( row );
        glVertexAttribDivisor( row, 1 );
    }

    glBindVertexArray( 0 );

    std::lock_guard<std::mutex> lock( m_mutex );
    m_changed = true; // upload again
}


bool SceneRenderer::upload()
{
    m_passes[0].clear();
    m_passes[1].clear();
    m_batches.clear();

    const kp_scene3d* scene = m_scene.get();

    if( !scene )
        return true;

    while( glGetError() != GL_NO_ERROR )
    {
    }

    glBindVertexArray( m_flatVao );

    size_t       count = 0;
    const float* flat = kp_scene3d_flat_vertices( scene, &count );
    glBindBuffer( GL_ARRAY_BUFFER, m_flatVertices );
    glBufferData( GL_ARRAY_BUFFER, static_cast<GLsizeiptr>( count * sizeof( float ) ), flat, GL_STATIC_DRAW );

    const uint32_t* flatIndices = kp_scene3d_flat_indices( scene, &count );
    glBufferData( GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>( count * sizeof( uint32_t ) ), flatIndices, GL_STATIC_DRAW );

    for( int back : { 0, 1 } )
    {
        for( int32_t i = 0; i < kp_scene3d_pass_count( scene, back ); i++ )
            m_passes[back].push_back( kp_scene3d_pass( scene, back, i ) );
    }

    // all meshes one after another in one buffer
    const int32_t       meshCount = kp_scene3d_mesh_count( scene );
    std::vector<size_t> firstVertex( static_cast<size_t>( meshCount ) ), firstIndex( static_cast<size_t>( meshCount ) );
    size_t              vertices = 0, indices = 0;

    for( int32_t m = 0; m < meshCount; m++ )
    {
        firstVertex[static_cast<size_t>( m )] = vertices;
        firstIndex[static_cast<size_t>( m )] = indices;
        kp_scene3d_mesh_vertices( scene, m, &count );
        vertices += count;
        kp_scene3d_mesh_indices( scene, m, &count );
        indices += count;
    }

    glBindVertexArray( m_solidVao );
    glBindBuffer( GL_ARRAY_BUFFER, m_solidVertices );
    glBufferData( GL_ARRAY_BUFFER, static_cast<GLsizeiptr>( vertices * sizeof( kp_vertex3 ) ), nullptr, GL_STATIC_DRAW );
    glBufferData( GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>( indices * sizeof( uint32_t ) ), nullptr, GL_STATIC_DRAW );

    std::vector<uint32_t> shifted;

    for( int32_t m = 0; m < meshCount && glGetError() == GL_NO_ERROR; m++ )
    {
        const size_t      at = static_cast<size_t>( m );
        const kp_vertex3* v = kp_scene3d_mesh_vertices( scene, m, &count );
        glBufferSubData( GL_ARRAY_BUFFER, static_cast<GLintptr>( firstVertex[at] * sizeof( kp_vertex3 ) ),
                         static_cast<GLsizeiptr>( count * sizeof( kp_vertex3 ) ), v );

        const uint32_t* idx = kp_scene3d_mesh_indices( scene, m, &count );
        shifted.resize( count );
        std::transform( idx, idx + count, shifted.begin(),
                        [&]( uint32_t i ) { return i + static_cast<uint32_t>( firstVertex[at] ); } );
        glBufferSubData( GL_ELEMENT_ARRAY_BUFFER, static_cast<GLintptr>( firstIndex[at] * sizeof( uint32_t ) ),
                         static_cast<GLsizeiptr>( count * sizeof( uint32_t ) ), shifted.data() );
    }

    // the instances of one mesh together
    std::vector<kp_instance3d> instances;

    for( int32_t i = 0; i < kp_scene3d_instance_count( scene ); i++ )
        instances.push_back( kp_scene3d_instance( scene, i ) );

    std::stable_sort( instances.begin(), instances.end(),
                      []( const kp_instance3d& a, const kp_instance3d& b )
                      { return a.translucent != b.translucent ? a.translucent < b.translucent : a.mesh < b.mesh; } );

    std::vector<float> matrices;
    matrices.reserve( instances.size() * 12 );
    m_instanceFootprints.clear();

    for( const kp_instance3d& inst : instances )
        m_instanceFootprints.push_back( inst.footprint );

    for( size_t i = 0; i < instances.size(); )
    {
        size_t end = i;

        for( ; end < instances.size() && instances[end].mesh == instances[i].mesh
               && instances[end].translucent == instances[i].translucent; end++ )
        {
            matrices.insert( matrices.end(), instances[end].matrix, instances[end].matrix + 12 );
        }

        kp_scene3d_mesh_indices( scene, instances[i].mesh, &count );

        Batch b;
        b.indexOffset = firstIndex[static_cast<size_t>( instances[i].mesh )] * sizeof( uint32_t );
        b.indexCount = static_cast<int>( count );
        b.instanceOffset = i * 12 * sizeof( float );
        b.firstInstance = i;
        b.instanceCount = static_cast<int>( end - i );
        b.translucent = instances[i].translucent != 0;

        if( b.indexCount > 0 )
            m_batches.push_back( b );

        i = end;
    }

    glBindBuffer( GL_ARRAY_BUFFER, m_instances );
    glBufferData( GL_ARRAY_BUFFER, static_cast<GLsizeiptr>( matrices.size() * sizeof( float ) ), matrices.data(), GL_STATIC_DRAW );
    uploadTints();
    glBindVertexArray( 0 );

    if( glGetError() != GL_NO_ERROR )
    {
        m_passes[0].clear();
        m_passes[1].clear();
        m_batches.clear();
        return false;
    }

    return true;
}


void SceneRenderer::bindInstances( const Batch& aBatch )
{
    glBindBuffer( GL_ARRAY_BUFFER, m_instances );

    for( GLuint row = 0; row < 3; row++ )
    {
        glVertexAttribPointer( 3 + row, 4, GL_FLOAT, GL_FALSE, 12 * sizeof( float ),
                               reinterpret_cast<const void*>( aBatch.instanceOffset + row * 4 * sizeof( float ) ) );
    }

    glBindBuffer( GL_ARRAY_BUFFER, m_tints );
    glVertexAttribPointer( 6, 1, GL_FLOAT, GL_FALSE, sizeof( float ),
                           reinterpret_cast<const void*>( aBatch.firstInstance * sizeof( float ) ) );
}


bool SceneRenderer::draw( int aWidth, int aHeight, const kp_camera3d& aCamera )
{
    bool changed = false;
    bool selectionChanged = false;

    {
        std::lock_guard<std::mutex> lock( m_mutex );

        if( m_changed )
        {
            m_scene = m_next;
            m_changed = false;
            changed = true;
        }

        if( m_selectedChanged )
        {
            m_selected = m_nextSelected;
            m_selectedChanged = false;
            selectionChanged = true;
        }
    }

    const bool uploaded = !changed || upload();

    if( selectionChanged && !changed )
        uploadTints();

    glViewport( 0, 0, aWidth, aHeight );
    glDisable( GL_SCISSOR_TEST );
    glDisable( GL_CULL_FACE );
    glDisable( GL_BLEND );
    glColorMask( GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE );
    glDepthMask( GL_TRUE );
    glStencilMask( 0xFF );
    glClearColor( 0.2f, 0.22f, 0.28f, 1.0f );
    glClearDepthf( 1.0f );
    glClearStencil( 0 );
    glClear( GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT );

    glDisable( GL_DEPTH_TEST );
    glDisable( GL_STENCIL_TEST );
    glUseProgram( m_backProgram );
    glBindVertexArray( m_emptyVao );
    glDrawArrays( GL_TRIANGLES, 0, 3 );

    if( !m_scene || aWidth <= 0 || aHeight <= 0 || m_batches.empty() )
        return uploaded;

    const double     aspect = static_cast<double>( aWidth ) / aHeight;
    const kp_frame3d frame = kp_camera3d_frame( &aCamera, m_scene.get(), aspect, 0 );

    // depth writes need the depth test on
    glEnable( GL_DEPTH_TEST );

    if( frame.face != 0 )
    {
        setFrame( m_flatProgram, frame );
        glBindVertexArray( m_flatVao );
        glEnable( GL_STENCIL_TEST );
        glDepthFunc( GL_ALWAYS );

        const GLint uZ = glGetUniformLocation( m_flatProgram, "uZ" );
        const GLint uColor = glGetUniformLocation( m_flatProgram, "uColor" );

        for( const kp_face_pass& p : m_passes[frame.face < 0 ? 1 : 0] )
        {
            const GLboolean color = p.color_write ? GL_TRUE : GL_FALSE;
            glColorMask( color, color, color, color );
            glDepthMask( p.depth_write ? GL_TRUE : GL_FALSE );
            glStencilFunc( GL_EQUAL, p.ref, static_cast<GLuint>( p.test ) );
            glStencilOp( GL_KEEP, GL_KEEP, p.write ? GL_REPLACE : GL_KEEP );
            glStencilMask( static_cast<GLuint>( p.write ) );
            glUniform1f( uZ, p.z );
            glUniform3f( uColor, p.r, p.g, p.b );
            glDrawElements( GL_TRIANGLES, static_cast<GLsizei>( p.index_count ), GL_UNSIGNED_INT,
                            reinterpret_cast<const void*>( static_cast<uintptr_t>( p.index_start ) * sizeof( uint32_t ) ) );
        }

        glColorMask( GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE );
        glDepthMask( GL_TRUE );
        glStencilMask( 0xFF );
        glDisable( GL_STENCIL_TEST );
    }

    setFrame( m_solidProgram, frame );
    glBindVertexArray( m_solidVao );
    glBindBuffer( GL_ARRAY_BUFFER, m_instances );
    glDepthFunc( GL_LESS );

    for( const Batch& b : m_batches ) // the translucent ones are last
    {
        if( b.translucent )
        {
            glEnable( GL_BLEND );
            glBlendFunc( GL_ONE, GL_ONE_MINUS_SRC_ALPHA );
            glDepthMask( GL_FALSE );
        }

        bindInstances( b );
        glDrawElementsInstanced( GL_TRIANGLES, b.indexCount, GL_UNSIGNED_INT, reinterpret_cast<const void*>( b.indexOffset ),
                                 b.instanceCount );
    }

    glDepthMask( GL_TRUE );
    glDisable( GL_BLEND );
    glBindVertexArray( 0 );
    return uploaded;
}
