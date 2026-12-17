/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * Software renderer of the 3D view, see render3d.h.
 */
#include "render3d.h"

#include "stb_image_write.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace
{

struct Vec
{
    float x, y, z;
};

struct Corner
{
    float clip[4];
    Vec   world, normal;
    float color[4];
};


class Painter
{
public:
    Painter( int aWidth, int aHeight, const kp_frame3d& aFrame ) :
            w( aWidth ),
            h( aHeight ),
            color( size_t( aWidth ) * size_t( aHeight ) * 3 ),
            depth( size_t( aWidth ) * size_t( aHeight ), 1.0f ),
            stencil( size_t( aWidth ) * size_t( aHeight ), 0 ),
            frame( aFrame )
    {
        for( int y = 0; y < h; ++y )
        {
            float t = float( y ) / float( h );

            for( int x = 0; x < w; ++x )
            {
                float* c = &color[( size_t( y ) * size_t( w ) + size_t( x ) ) * 3];
                c[0] = 0.16f + 0.10f * t;
                c[1] = 0.18f + 0.11f * t;
                c[2] = 0.23f + 0.12f * t;
            }
        }
    }

    Corner Project( Vec aWorld, Vec aNormal, const float aColor[4] ) const
    {
        Corner       c;
        const float* m = frame.view_projection;

        for( int r = 0; r < 4; ++r )
            c.clip[r] = m[r] * aWorld.x + m[4 + r] * aWorld.y + m[8 + r] * aWorld.z + m[12 + r];

        c.world = aWorld;
        c.normal = aNormal;
        std::copy( aColor, aColor + 4, c.color );
        return c;
    }

    /// aPass = face recipe (no depth test), null = solid with a depth test.
    void Triangle( const Corner& a, const Corner& b, const Corner& c, const kp_face_pass* aPass )
    {
        // cut at the near plane
        std::vector<Corner> poly;
        const Corner*       in[3] = { &a, &b, &c };

        for( int k = 0; k < 3; ++k )
        {
            const Corner &p = *in[k], &q = *in[( k + 1 ) % 3];
            float         dp = p.clip[2] + p.clip[3], dq = q.clip[2] + q.clip[3];

            if( dp > 0 )
                poly.push_back( p );

            if( ( dp > 0 ) != ( dq > 0 ) )
                poly.push_back( between( p, q, dp / ( dp - dq ) ) );
        }

        for( size_t k = 2; k < poly.size(); ++k )
            fill( poly[0], poly[k - 1], poly[k], aPass );
    }

    int                  w, h;
    std::vector<float>   color, depth;
    std::vector<uint8_t> stencil;

private:
    static Corner between( const Corner& p, const Corner& q, float t )
    {
        Corner out;
        auto   mix = [&]( float a, float b ) { return a + ( b - a ) * t; };

        for( int k = 0; k < 4; ++k )
        {
            out.clip[k] = mix( p.clip[k], q.clip[k] );
            out.color[k] = mix( p.color[k], q.color[k] );
        }

        out.world = { mix( p.world.x, q.world.x ), mix( p.world.y, q.world.y ), mix( p.world.z, q.world.z ) };
        out.normal = { mix( p.normal.x, q.normal.x ), mix( p.normal.y, q.normal.y ), mix( p.normal.z, q.normal.z ) };
        return out;
    }

    void fill( const Corner& a, const Corner& b, const Corner& c, const kp_face_pass* aPass )
    {
        const Corner* v[3] = { &a, &b, &c };
        double        x[3], y[3], z[3], inv[3];

        for( int k = 0; k < 3; ++k )
        {
            inv[k] = 1.0 / double( v[k]->clip[3] );
            x[k] = ( v[k]->clip[0] * inv[k] * 0.5 + 0.5 ) * w;
            y[k] = ( 0.5 - v[k]->clip[1] * inv[k] * 0.5 ) * h;
            z[k] = v[k]->clip[2] * inv[k] * 0.5 + 0.5;
        }

        double area = ( x[1] - x[0] ) * ( y[2] - y[0] ) - ( y[1] - y[0] ) * ( x[2] - x[0] );

        if( std::fabs( area ) < 1e-12 )
            return;

        int x0 = std::max( 0, int( std::floor( std::min( { x[0], x[1], x[2] } ) - 0.5 ) ) );
        int x1 = std::min( w - 1, int( std::ceil( std::max( { x[0], x[1], x[2] } ) ) ) );
        int y0 = std::max( 0, int( std::floor( std::min( { y[0], y[1], y[2] } ) - 0.5 ) ) );
        int y1 = std::min( h - 1, int( std::ceil( std::max( { y[0], y[1], y[2] } ) ) ) );

        for( int py = y0; py <= y1; ++py )
        {
            for( int px = x0; px <= x1; ++px )
            {
                double sx = px + 0.5, sy = py + 0.5;
                double l[3];
                bool   inside = true;

                for( int k = 0; k < 3; ++k )
                {
                    int i = ( k + 1 ) % 3, j = ( k + 2 ) % 3;
                    l[k] = ( ( x[j] - x[i] ) * ( sy - y[i] ) - ( y[j] - y[i] ) * ( sx - x[i] ) ) / area;
                    inside = inside && l[k] >= 0;
                }

                if( !inside )
                    continue;

                size_t at = size_t( py ) * size_t( w ) + size_t( px );
                float  d = float( l[0] * z[0] + l[1] * z[1] + l[2] * z[2] );

                if( aPass )
                {
                    if( ( stencil[at] & aPass->test ) != ( aPass->ref & aPass->test ) )
                        continue;

                    stencil[at] = uint8_t( ( stencil[at] & ~aPass->write ) | ( aPass->ref & aPass->write ) );

                    if( aPass->depth_write )
                        depth[at] = d;

                    if( !aPass->color_write )
                        continue;
                }
                else if( d > depth[at] )
                {
                    continue;
                }

                double p[3], sum = 0;

                for( int k = 0; k < 3; ++k )
                {
                    p[k] = l[k] * inv[k];
                    sum += p[k];
                }

                auto lerp = [&]( auto get ) { return float( ( get( a ) * p[0] + get( b ) * p[1] + get( c ) * p[2] ) / sum ); };

                Vec world { lerp( []( const Corner& q ) { return q.world.x; } ), lerp( []( const Corner& q ) { return q.world.y; } ),
                            lerp( []( const Corner& q ) { return q.world.z; } ) };
                Vec normal { lerp( []( const Corner& q ) { return q.normal.x; } ),
                             lerp( []( const Corner& q ) { return q.normal.y; } ),
                             lerp( []( const Corner& q ) { return q.normal.z; } ) };

                float shade, shine;
                light( world, normal, shade, shine );

                float  alpha = a.color[3];
                float* out = &color[at * 3];

                for( int k = 0; k < 3; ++k )
                {
                    float value = lerp( [k]( const Corner& q ) { return q.color[k]; } ) * shade + shine;
                    out[k] = out[k] * ( 1 - alpha ) + std::min( value, 1.0f ) * alpha;
                }

                if( !aPass && alpha >= 1 )
                    depth[at] = d;
            }
        }
    }

    /// The same sums as the shaders of the apps.
    void light( const Vec& aWorld, Vec n, float& aShade, float& aShine ) const
    {
        Vec   v { frame.eye[0] - aWorld.x, frame.eye[1] - aWorld.y, frame.eye[2] - aWorld.z };
        float lv = std::sqrt( v.x * v.x + v.y * v.y + v.z * v.z ), ln = std::sqrt( n.x * n.x + n.y * n.y + n.z * n.z );
        v = { v.x / lv, v.y / lv, v.z / lv };
        n = ln > 1e-6f ? Vec { n.x / ln, n.y / ln, n.z / ln } : v;

        float nv = n.x * v.x + n.y * v.y + n.z * v.z;

        if( nv < 0 )
        {
            n = { -n.x, -n.y, -n.z };
            nv = -nv;
        }

        Vec   k { frame.key_light[0], frame.key_light[1], frame.key_light[2] };
        float nk = std::max( 0.0f, n.x * k.x + n.y * k.y + n.z * k.z );
        Vec   half { k.x + v.x, k.y + v.y, k.z + v.z };
        float lh = std::sqrt( half.x * half.x + half.y * half.y + half.z * half.z );
        float nh = std::max( 0.0f, ( n.x * half.x + n.y * half.y + n.z * half.z ) / lh );

        aShade = frame.ambient + frame.key * nk + frame.head * nv;
        aShine = frame.gloss * std::pow( nh, frame.shininess );
    }

    kp_frame3d frame;
};

/// Adds the STEP files of the project folder that the board asks for, as the apps do.
int addProjectModels( kp_part_models* aModels, const std::string& aBoard, const std::string& aFolder )
{
    namespace fs = std::filesystem;

    std::error_code ec;
    fs::path        root = fs::u8path( aFolder.empty() ? aBoard : aFolder );
    int             added = 0;

    if( aFolder.empty() )
        root = fs::absolute( root, ec ).parent_path();

    for( fs::recursive_directory_iterator it( root, fs::directory_options::skip_permission_denied, ec ), end;
         !ec && it != end; it.increment( ec ) )
    {
        std::string name = it->path().u8string();

        if( !it->is_regular_file( ec ) || !kp_part_models_wants( aModels, name.c_str() ) )
            continue;

        std::ifstream in( it->path(), std::ios::binary );
        std::string   data { std::istreambuf_iterator<char>( in ), std::istreambuf_iterator<char>() };
        added += kp_part_models_add( aModels, name.c_str(), data.data(), data.size() );
    }

    kp_part_models_search_done( aModels );
    return added;
}

} // namespace


int CmdRender3D( int argc, char** argv, kp_board* ( *aLoad )( const char* aPath ) )
{
    using Clock = std::chrono::steady_clock;

    const char* path = argv[0];
    const char* outPath = argv[1];
    std::string packPath, project;
    int         width = 1200, height = 0;
    double      zoom = 1, moveX = 0, moveY = 0;
    bool        list = false, boxesOnly = false;
    kp_camera3d camera { { 0, 0, 0 }, -25, 50, 100 };

    for( int i = 2; i < argc; ++i )
    {
        std::string a = argv[i];

        if( a == "--models" && i + 1 < argc )
            packPath = argv[++i];
        else if( a == "--project" && i + 1 < argc )
            project = argv[++i];
        else if( a == "--yaw" && i + 1 < argc )
            camera.yaw = atof( argv[++i] );
        else if( a == "--pitch" && i + 1 < argc )
            camera.pitch = atof( argv[++i] );
        else if( a == "--zoom" && i + 1 < argc )
            zoom = atof( argv[++i] );
        else if( a == "--move" && i + 2 < argc )
        {
            moveX = atof( argv[++i] );
            moveY = atof( argv[++i] );
        }
        else if( a == "--height" && i + 1 < argc )
            height = atoi( argv[++i] );
        else if( a == "--list" )
            list = true;
        else if( a == "--boxes" )
            boxesOnly = true;
        else
            width = atoi( argv[i] );
    }

    width = std::clamp( width, 16, 8000 );
    height = height > 0 ? std::clamp( height, 16, 8000 ) : width * 3 / 4;

    std::string data;
    kp_libpack* pack = nullptr;

    if( !packPath.empty() )
    {
        std::ifstream in( packPath, std::ios::binary );
        data.assign( std::istreambuf_iterator<char>( in ), std::istreambuf_iterator<char>() );

        char error[256] = { 0 };
        pack = kp_libpack_open( data.data(), data.size(), error, sizeof( error ) );

        if( !pack )
        {
            fprintf( stderr, "%s: %s\n", packPath.c_str(), error );
            return 1;
        }
    }

    kp_board* board = aLoad( path );

    if( !board )
        return 1;

    auto        t0 = Clock::now();
    kp_part_models* own = kp_part_models_create();
    int             files = 0;

    if( !boxesOnly && kp_part_models_update( own, board, pack ) > 0 )
        files = addProjectModels( own, path, project );

    double          modelMs = std::chrono::duration<double, std::milli>( Clock::now() - t0 ).count();

    t0 = Clock::now();
    kp_scene3d* scene = kp_scene3d_build( board, boxesOnly ? nullptr : pack, own );
    double      ms = std::chrono::duration<double, std::milli>( Clock::now() - t0 ).count();
    kp_part_models_free( own );
    printf( "own models: %d files of the project, %.0f ms\n", files, modelMs );

    if( !scene )
    {
        fprintf( stderr, "no 3D view of %s\n", path );
        kp_board_free( board );
        return 1;
    }

    size_t triangles = 0, unique = 0, bytes = 0;

    for( int32_t k = 0; k < kp_scene3d_mesh_count( scene ); ++k )
    {
        size_t nv = 0, ni = 0;
        kp_scene3d_mesh_vertices( scene, k, &nv );
        kp_scene3d_mesh_indices( scene, k, &ni );
        unique += ni / 3;
        bytes += nv * sizeof( kp_vertex3 ) + ni * 4;
    }

    for( int32_t k = 0; k < kp_scene3d_instance_count( scene ); ++k )
    {
        kp_instance3d i = kp_scene3d_instance( scene, k );
        size_t        ni = 0;
        kp_scene3d_mesh_indices( scene, i.mesh, &ni );
        triangles += ni / 3;

        // the exact box of the part, for comparing with KiCad
        if( list )
        {
            size_t            nv = 0;
            const kp_vertex3* v = kp_scene3d_mesh_vertices( scene, i.mesh, &nv );
            float             lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };

            for( size_t n = 0; n < nv; ++n )
            {
                for( int axis = 0; axis < 3; ++axis )
                {
                    const float* m = &i.matrix[axis * 4];
                    float        p = m[0] * v[n].x + m[1] * v[n].y + m[2] * v[n].z + m[3];
                    lo[axis] = std::min( lo[axis], p );
                    hi[axis] = std::max( hi[axis], p );
                }
            }

            printf( "instance\t%d\t%d\t%d\t%.4f\t%.4f\t%.4f\t%.4f\t%.4f\t%.4f\t%s\n", i.footprint, i.translucent,
                    i.footprint >= 0 ? kp_board_footprint_back( board, i.footprint ) : 0, lo[0], lo[1], lo[2],
                    hi[0], hi[1], hi[2], kp_board_footprint_ref( board, i.footprint ) );
        }
    }

    const int    SS = 2;
    const double aspect = double( width ) / height;

    kp_camera3d_fit( &camera, scene, aspect );
    kp_camera3d_pan( &camera, moveX, moveY );
    kp_camera3d_zoom( &camera, scene, zoom, 0, 0 );

    kp_frame3d frame = kp_camera3d_frame( &camera, scene, aspect, 0 );
    Painter    painter( width * SS, height * SS, frame );

    const float*    flat = kp_scene3d_flat_vertices( scene, nullptr );
    const uint32_t* flatIdx = kp_scene3d_flat_indices( scene, nullptr );
    const int       back = frame.face < 0 ? 1 : 0;

    for( int32_t k = 0; frame.face != 0 && k < kp_scene3d_pass_count( scene, back ); ++k )
    {
        kp_face_pass pass = kp_scene3d_pass( scene, back, k );
        const float  color[4] = { pass.r, pass.g, pass.b, 1 };

        for( uint32_t n = 0; n + 2 < pass.index_count; n += 3 )
        {
            Corner c[3];

            for( uint32_t q = 0; q < 3; ++q )
            {
                uint32_t v = flatIdx[pass.index_start + n + q];
                c[q] = painter.Project( { flat[v * 2], -flat[v * 2 + 1], pass.z }, { 0, 0, back ? -1.0f : 1.0f }, color );
            }

            painter.Triangle( c[0], c[1], c[2], &pass );
        }
    }

    for( int translucent : { 0, 1 } )
    {
        for( int32_t k = 0; k < kp_scene3d_instance_count( scene ); ++k )
        {
            kp_instance3d i = kp_scene3d_instance( scene, k );

            if( i.translucent != translucent )
                continue;

            size_t              nv = 0, ni = 0;
            const kp_vertex3*   v = kp_scene3d_mesh_vertices( scene, i.mesh, &nv );
            const uint32_t*     idx = kp_scene3d_mesh_indices( scene, i.mesh, &ni );
            std::vector<Corner> corners( nv );
            const float*        m = i.matrix;

            for( size_t n = 0; n < nv; ++n )
            {
                Vec   p { m[0] * v[n].x + m[1] * v[n].y + m[2] * v[n].z + m[3], m[4] * v[n].x + m[5] * v[n].y + m[6] * v[n].z + m[7],
                        m[8] * v[n].x + m[9] * v[n].y + m[10] * v[n].z + m[11] };
                float x = v[n].nx, y = v[n].ny, z = v[n].nz;
                Vec   q { m[0] * x + m[1] * y + m[2] * z, m[4] * x + m[5] * y + m[6] * z, m[8] * x + m[9] * y + m[10] * z };
                float color[4] = { v[n].r / 255.0f, v[n].g / 255.0f, v[n].b / 255.0f, v[n].a / 255.0f };
                corners[n] = painter.Project( p, q, color );
            }

            for( size_t n = 0; n + 2 < ni; n += 3 )
                painter.Triangle( corners[idx[n]], corners[idx[n + 1]], corners[idx[n + 2]], nullptr );
        }
    }

    std::vector<uint8_t> img( size_t( width ) * size_t( height ) * 3 );

    for( int y = 0; y < height; ++y )
    {
        for( int x = 0; x < width; ++x )
        {
            for( int ch = 0; ch < 3; ++ch )
            {
                float sum = 0;

                for( int sy = 0; sy < SS; ++sy )
                {
                    for( int sx = 0; sx < SS; ++sx )
                        sum += painter.color[( size_t( y * SS + sy ) * size_t( painter.w ) + size_t( x * SS + sx ) ) * 3 + size_t( ch )];
                }

                img[( size_t( y ) * size_t( width ) + size_t( x ) ) * 3 + size_t( ch )] =
                        uint8_t( std::clamp( int( std::lround( sum / ( SS * SS ) * 255 ) ), 0, 255 ) );
            }
        }
    }

    int ok = stbi_write_png( outPath, width, height, 3, img.data(), width * 3 );

    printf( "%s: parts=%d boxes=%d meshes=%d triangles=%zu (drawn %zu) memory=%.1fMB outline=%s build=%.0fms -> %s\n", path,
            kp_scene3d_part_count( scene ), kp_scene3d_missing_count( scene ), kp_scene3d_mesh_count( scene ), unique, triangles,
            double( bytes ) / 1048576, kp_scene3d_outline_closed( scene ) ? "closed" : "open", ms, ok ? outPath : "WRITE FAILED" );

    for( int32_t k = 0; list && k < kp_scene3d_missing_count( scene ); ++k )
        printf( "box\t%s\n", kp_scene3d_missing_reference( scene, k ) );

    kp_scene3d_free( scene );
    kp_board_free( board );
    kp_libpack_free( pack );
    return ok ? 0 : 1;
}


int CmdCheckCamera( const char* aPath, kp_board* ( *aLoad )( const char* aPath ) )
{
    kp_board*   board = aLoad( aPath );
    kp_scene3d* scene = board ? kp_scene3d_build( board, nullptr, nullptr ) : nullptr;

    if( !scene )
        return 1;

    // a point of the world on the screen: screen heights from the centre, y down; depth as in clip space
    auto project = []( const kp_frame3d& f, const double p[3], double aspect, double out[3] )
    {
        double c[4];

        for( int r = 0; r < 4; ++r )
            c[r] = f.view_projection[r] * p[0] + f.view_projection[4 + r] * p[1] + f.view_projection[8 + r] * p[2] + f.view_projection[12 + r];

        out[0] = c[0] / c[3] / 2 * aspect;
        out[1] = -c[1] / c[3] / 2;
        out[2] = c[2] / c[3];
        return c[3] > 0;
    };

    // all corners of the board's edge
    std::vector<std::array<double, 3>> corners;
    size_t                             nv = 0;
    const kp_vertex3*                  v = kp_scene3d_mesh_vertices( scene, 0, &nv );

    for( size_t k = 0; k < nv; ++k )
        corners.push_back( { v[k].x, v[k].y, v[k].z } );

    int    views = 0, bad = 0;
    double worst = 0;

    for( double aspect : { 0.45, 1.0, 1.6, 2.4 } )
    {
        for( int yaw = -180; yaw <= 180; yaw += 30 )
        {
            for( int pitch = -90; pitch <= 90; pitch += 15 )
            {
                kp_camera3d cam { { 0, 0, 0 }, double( yaw ), double( pitch ), 50 };
                kp_camera3d_fit( &cam, scene, aspect );
                ++views;

                for( int metal : { 0, 1 } )
                {
                    kp_frame3d f = kp_camera3d_frame( &cam, scene, aspect, metal );

                    for( const auto& p : corners )
                    {
                        double s[3];

                        if( !project( f, p.data(), aspect, s ) || std::fabs( s[0] ) > aspect / 2 || std::fabs( s[1] ) > 0.5
                            || s[2] > 1 || s[2] < ( metal ? 0 : -1 ) )
                        {
                            ++bad;
                            break;
                        }
                    }
                }

                // a point of the target plane stays under the finger while zooming, and follows it when panning
                double x = 0.3 * aspect * ( yaw % 60 ? 1 : -1 ), y = -0.25, scale = 2 * std::tan( 15 * 3.14159265358979 / 180 ) * cam.distance;
                kp_camera3d moved = cam;
                kp_camera3d_pan( &moved, -x, -y );

                double at[3] = { moved.target[0], moved.target[1], moved.target[2] }, before[3], after[3];
                project( kp_camera3d_frame( &cam, scene, aspect, 0 ), at, aspect, before );
                kp_camera3d_zoom( &cam, scene, 2.5, x, y );
                project( kp_camera3d_frame( &cam, scene, aspect, 0 ), at, aspect, after );

                double off = std::max( { std::fabs( before[0] - x ), std::fabs( before[1] - y ), std::fabs( after[0] - x ), std::fabs( after[1] - y ) } );
                worst = std::max( worst, off );

                if( off > 1e-3 || scale <= 0 )
                    ++bad;
            }
        }
    }

    printf( "camera views=%d bad=%d worst=%.6f\n", views, bad, worst );
    kp_scene3d_free( scene );
    kp_board_free( board );
    return bad ? 1 : 0;
}
