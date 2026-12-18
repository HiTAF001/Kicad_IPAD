/*
 * Netloom - PCB design for iPad
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * The pack of 3D models, see model_pack.h.
 */
#include "model_pack.h"
#include "part_models.h"
#include "mesh_files.h"
#include "vrml.h"

#include "json.h"
#include "libpack.h"
#include "model3d.h"
#include "scene3d.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

static bool readFile( const std::filesystem::path& aPath, std::string& aOut )
{
    std::ifstream f( aPath, std::ios::binary );

    if( !f )
        return false;

    aOut.assign( std::istreambuf_iterator<char>( f ), std::istreambuf_iterator<char>() );
    return true;
}


/// The models of one GLB file made by tools/library/export_models.py: node "M<i>" = list entry i.
/// GLB is in metres with Y up; the result is in KiCad's model frame (millimetres, Z up).
static bool readModelGlb( const std::string& aData, std::vector<std::vector<kp::ModelPart>>& aModels, std::string& aError )
{
    auto u32 = [&]( size_t at )
    {
        uint32_t v = 0;

        for( size_t k = 0; k < 4; ++k )
            v |= uint32_t( uint8_t( aData[at + k] ) ) << ( 8 * k );

        return v;
    };

    if( aData.size() < 28 || aData.compare( 0, 4, "glTF" ) != 0 || u32( 12 ) > aData.size() - 28 )
    {
        aError = "not a GLB file";
        return false;
    }

    size_t     jsonSize = u32( 12 ), bin = 20 + jsonSize + 8;
    kp::JValue root;

    if( !kp::ParseJson( aData.data() + 20, jsonSize, root, aError ) )
        return false;

    auto list = [&]( const char* aKey ) -> const std::vector<kp::JValue>&
    {
        static const std::vector<kp::JValue> none;
        const kp::JValue*                    v = root.Get( aKey );
        return v ? v->arr : none;
    };

    auto number = []( const kp::JValue& aNode, const char* aKey, double aDefault )
    {
        const kp::JValue* v = aNode.Get( aKey );
        return v ? v->Num( aDefault ) : aDefault;
    };

    struct View
    {
        const char* data = nullptr;
        size_t      count = 0;
        int         type = 0;
    };

    auto accessor = [&]( int aIndex )
    {
        const kp::JValue& a = list( "accessors" ).at( size_t( aIndex ) );
        const kp::JValue& v = list( "bufferViews" ).at( size_t( number( a, "bufferView", 0 ) ) );
        View              out;
        size_t            at = bin + size_t( number( v, "byteOffset", 0 ) ) + size_t( number( a, "byteOffset", 0 ) );

        out.count = size_t( number( a, "count", 0 ) );
        out.type = int( number( a, "componentType", 0 ) );

        if( at + out.count * 2 > aData.size() )
            throw std::runtime_error( "accessor outside the file" );

        out.data = aData.data() + at;
        return out;
    };

    using Mat = std::array<double, 12>; // rows of a 3 x 4 matrix

    auto multiply = []( const Mat& a, const Mat& b )
    {
        Mat m {};

        for( size_t r = 0; r < 3; ++r )
        {
            for( size_t c = 0; c < 4; ++c )
                m[r * 4 + c] = a[r * 4] * b[c] + a[r * 4 + 1] * b[4 + c] + a[r * 4 + 2] * b[8 + c] + ( c == 3 ? a[r * 4 + 3] : 0 );
        }

        return m;
    };

    auto local = [&]( const kp::JValue& aNode, bool aSkipTranslation )
    {
        Mat m { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 };

        if( const kp::JValue* v = aNode.Get( "matrix" ) )
        {
            for( size_t r = 0; r < 3; ++r )
            {
                for( size_t c = 0; c < 4; ++c )
                    m[r * 4 + c] = v->arr.at( c * 4 + r ).Num( 0 );
            }
        }

        double s[3] = { 1, 1, 1 }, q[4] = { 0, 0, 0, 1 };

        if( const kp::JValue* v = aNode.Get( "scale" ) )
        {
            for( size_t k = 0; k < 3; ++k )
                s[k] = v->arr.at( k ).Num( 1 );
        }

        if( const kp::JValue* v = aNode.Get( "rotation" ) )
        {
            for( size_t k = 0; k < 4; ++k )
                q[k] = v->arr.at( k ).Num( 0 );
        }

        if( !aNode.Get( "matrix" ) )
        {
            double x = q[0], y = q[1], z = q[2], w = q[3];
            m = { ( 1 - 2 * ( y * y + z * z ) ) * s[0], 2 * ( x * y - z * w ) * s[1], 2 * ( x * z + y * w ) * s[2], 0,
                  2 * ( x * y + z * w ) * s[0], ( 1 - 2 * ( x * x + z * z ) ) * s[1], 2 * ( y * z - x * w ) * s[2], 0,
                  2 * ( x * z - y * w ) * s[0], 2 * ( y * z + x * w ) * s[1], ( 1 - 2 * ( x * x + y * y ) ) * s[2], 0 };

            if( const kp::JValue* v = aNode.Get( "translation" ) )
            {
                for( size_t k = 0; k < 3; ++k )
                    m[k * 4 + 3] = v->arr.at( k ).Num( 0 );
            }
        }

        if( aSkipTranslation )
            m[3] = m[7] = m[11] = 0;

        return m;
    };

    auto srgb = []( double aLinear )
    {
        double v = aLinear <= 0.0031308 ? 12.92 * aLinear : 1.055 * std::pow( aLinear, 1 / 2.4 ) - 0.055;
        return uint8_t( std::lround( 255 * std::clamp( v, 0.0, 1.0 ) ) );
    };

    std::function<void( int, const Mat&, std::vector<kp::ModelPart>&, int )> add =
            [&]( int aNode, const Mat& aTo, std::vector<kp::ModelPart>& aOut, int aDepth )
    {
        const kp::JValue& node = list( "nodes" ).at( size_t( aNode ) );

        if( aDepth > 50 )
            throw std::runtime_error( "nodes too deep" );

        if( const kp::JValue* mesh = node.Get( "mesh" ) )
        {
            const kp::JValue* prims = list( "meshes" ).at( size_t( mesh->Num( 0 ) ) ).Get( "primitives" );

            for( const kp::JValue& prim : prims ? prims->arr : std::vector<kp::JValue>() )
            {
                const kp::JValue* attributes = prim.Get( "attributes" );

                // loose points and lines of a model without bodies cannot be shaded
                if( int( number( prim, "mode", 4 ) ) < 4 )
                    continue;

                if( int( number( prim, "mode", 4 ) ) != 4 || !attributes || !prim.Get( "indices" ) )
                    throw std::runtime_error( "unexpected primitive" );

                View          pos = accessor( int( number( *attributes, "POSITION", -1 ) ) );
                View          idx = accessor( int( number( prim, "indices", -1 ) ) );
                kp::ModelPart part;

                if( const kp::JValue* material = prim.Get( "material" ) )
                {
                    const kp::JValue* base = list( "materials" )
                                                     .at( size_t( material->Num( 0 ) ) )
                                                     .Path( { "pbrMetallicRoughness", "baseColorFactor" } );

                    for( size_t k = 0; base && k < 4; ++k )
                        part.color[k] = k < 3 ? srgb( base->arr.at( k ).Num( 1 ) ) : uint8_t( std::lround( 255 * base->arr.at( k ).Num( 1 ) ) );
                }

                if( pos.type != 5126 || ( idx.type != 5123 && idx.type != 5125 )
                    || pos.data + pos.count * 12 > aData.data() + aData.size()
                    || idx.data + idx.count * ( idx.type == 5125 ? 4 : 2 ) > aData.data() + aData.size() )
                {
                    throw std::runtime_error( "unexpected accessor" );
                }

                part.corners.reserve( idx.count * 3 );

                for( size_t i = 0; i < idx.count; ++i )
                {
                    uint32_t n = 0;
                    memcpy( &n, idx.data + i * ( idx.type == 5125 ? 4 : 2 ), idx.type == 5125 ? 4 : 2 );

                    if( n >= pos.count )
                        throw std::runtime_error( "index outside the mesh" );

                    float p[3];
                    memcpy( p, pos.data + size_t( n ) * 12, 12 );

                    double g[3];

                    for( size_t r = 0; r < 3; ++r )
                        g[r] = 1000 * ( aTo[r * 4] * p[0] + aTo[r * 4 + 1] * p[1] + aTo[r * 4 + 2] * p[2] + aTo[r * 4 + 3] );

                    part.corners.push_back( float( g[0] ) );
                    part.corners.push_back( float( -g[2] ) );
                    part.corners.push_back( float( g[1] ) );
                }

                aOut.push_back( std::move( part ) );
            }
        }

        if( const kp::JValue* children = node.Get( "children" ) )
        {
            for( const kp::JValue& child : children->arr )
            {
                int index = int( child.Num( 0 ) );
                add( index, multiply( aTo, local( list( "nodes" ).at( size_t( index ) ), false ) ), aOut, aDepth + 1 );
            }
        }
    };

    try
    {
        const std::vector<kp::JValue>& nodes = list( "nodes" );

        for( size_t i = 0; i < nodes.size(); ++i )
        {
            const kp::JValue* name = nodes[i].Get( "name" );

            if( !name || name->s.size() < 2 || name->s[0] != 'M' || name->s.find_first_not_of( "0123456789", 1 ) != std::string::npos )
                continue;

            size_t index = size_t( atoi( name->s.c_str() + 1 ) );

            if( index < aModels.size() && nodes[i].Get( "translation" ) )
                add( int( i ), local( nodes[i], true ), aModels[index], 0 );
        }
    }
    catch( const std::exception& e )
    {
        aError = e.what();
        return false;
    }

    return true;
}


static bool writeFile( const char* aPath, const std::string& aData )
{
    FILE* f = fopen( aPath, "wb" );
    bool  ok = f && fwrite( aData.data(), 1, aData.size(), f ) == aData.size();

    if( f )
        ok = fclose( f ) == 0 && ok;

    return ok;
}


int PackModels( int argc, char** argv )
{
    namespace fs = std::filesystem;

    std::string version;

    for( int i = 4; i + 1 < argc; ++i )
    {
        if( !strcmp( argv[i], "--version" ) )
            version = argv[++i];
    }

    std::vector<fs::path> folders;

    for( const auto& dir : fs::directory_iterator( fs::path( argv[2] ) / "glb" ) )
    {
        if( fs::exists( dir.path() / "m.glb" ) && fs::exists( dir.path() / "list.json" ) )
            folders.push_back( dir.path() );
    }

    std::sort( folders.begin(), folders.end() );

    struct Result
    {
        std::vector<std::string> names, data;
        std::string              error;
        size_t                   triangles = 0, vertices = 0, raw = 0;
    };

    std::vector<Result> results( folders.size() );
    std::atomic<size_t> next( 0 );

    auto work = [&]()
    {
        for( size_t f; ( f = next.fetch_add( 1 ) ) < folders.size(); )
        {
            Result&     r = results[f];
            std::string glb, json;
            kp::JValue  names;

            if( !readFile( folders[f] / "m.glb", glb )
                || !readFile( folders[f] / "list.json", json )
                || !kp::ParseJson( json.data(), json.size(), names, r.error ) )
            {
                r.error = "cannot read " + folders[f].string();
                continue;
            }

            std::vector<std::vector<kp::ModelPart>> models( names.arr.size() );

            if( !readModelGlb( glb, models, r.error ) )
                continue;

            for( size_t m = 0; m < models.size(); ++m )
            {
                std::string data = kp::EncodeModel( models[m] );
                kp::Model3D back;

                if( !kp::DecodeModel( data, back ) )
                {
                    r.error = names.arr[m].s + ": the packed model cannot be read";
                    break;
                }

                r.triangles += back.indices.size() / 3;
                r.vertices += back.vertices.size();
                r.raw += data.size();
                r.names.push_back( names.arr[m].s );
                r.data.push_back( back.indices.empty() ? std::string() : std::move( data ) );
            }
        }
    };

    std::vector<std::thread> threads;

    for( unsigned t = 0; t < std::max( 1u, std::thread::hardware_concurrency() / 2 ); ++t )
        threads.emplace_back( work );

    for( std::thread& t : threads )
        t.join();

    std::map<std::string, std::map<std::string, const std::string*>> libraries;
    size_t triangles = 0, vertices = 0, raw = 0, count = 0, empty = 0;

    for( const Result& r : results )
    {
        if( !r.error.empty() )
        {
            fprintf( stderr, "%s\n", r.error.c_str() );
            return 1;
        }

        for( size_t i = 0; i < r.names.size(); ++i )
        {
            size_t slash = r.names[i].find( '/' );

            if( r.data[i].empty() )
            {
                printf( "empty: %s\n", r.names[i].c_str() );
                ++empty;
                continue;
            }

            libraries[fs::path( r.names[i].substr( 0, slash ) ).stem().string()][r.names[i].substr( slash + 1 )] = &r.data[i];
            ++count;
        }

        triangles += r.triangles;
        vertices += r.vertices;
        raw += r.raw;
    }

    if( count == 0 )
    {
        fprintf( stderr, "no models in %s\n", argv[2] );
        return 1;
    }

    kp::LibPackWriter writer( kp::LibPack::MODELS, "KiCad 3D model library, converted to triangles", version, "CC-BY-SA 4.0" );

    for( const auto& [library, models] : libraries )
    {
        for( const auto& [name, data] : models )
            writer.Add( library, name, "", "", *data );
    }

    std::string out = writer.Finish();
    bool        ok = writeFile( argv[3], out );

    printf( "models=%zu empty=%zu triangles=%zu vertices=%zu raw=%.1fMB pack=%.2fMB %s\n", count, empty, triangles, vertices,
            double( raw ) / 1048576, double( out.size() ) / 1048576, ok ? "written" : "WRITE FAILED" );
    return ok ? 0 : 1;
}


int PackModelsFor( int argc, char** argv )
{
    if( argc < 5 )
        return 2;

    std::string data;

    if( !readFile( argv[2], data ) )
    {
        fprintf( stderr, "cannot read %s\n", argv[2] );
        return 1;
    }

    kp::LibPack        pack( reinterpret_cast<const uint8_t*>( data.data() ), data.size() );
    kp::LibPackWriter  writer( kp::LibPack::MODELS, pack.Source(), pack.Version(), pack.Licence() );
    std::set<int32_t>  wanted;
    const std::string  key = "(model \"";

    for( int i = 4; i < argc; ++i )
    {
        std::string text;

        if( !readFile( argv[i], text ) )
        {
            fprintf( stderr, "cannot read %s\n", argv[i] );
            return 1;
        }

        for( size_t at = text.find( key ); at != std::string::npos; at = text.find( key, at + 1 ) )
        {
            size_t  from = at + key.size();
            int32_t item = kp::FindModel( pack, text.substr( from, text.find( '"', from ) - from ) );

            if( item >= 0 )
                wanted.insert( item );
        }
    }

    for( int32_t item : wanted )
    {
        std::string model;

        if( !pack.Read( item, model ) )
            return 1;

        writer.Add( pack.Libraries()[size_t( pack.Items()[size_t( item )].library )].name, pack.Items()[size_t( item )].name, "", "", model );
    }

    std::string out = writer.Finish();
    bool        ok = writeFile( argv[3], out );
    printf( "models=%zu pack=%.1fKB %s\n", wanted.size(), double( out.size() ) / 1024, ok ? "written" : "WRITE FAILED" );
    return ok ? 0 : 1;
}


int CheckModels( const char* aPack )
{
    std::string data;

    if( !readFile( aPack, data ) )
    {
        fprintf( stderr, "cannot read %s\n", aPack );
        return 1;
    }

    kp::LibPack pack( reinterpret_cast<const uint8_t*>( data.data() ), data.size() );
    size_t      bad = 0, damaged = 0, refused = 0;
    uint32_t    seed = 12345;

    auto random = [&]() { return seed = seed * 1664525u + 1013904223u, seed >> 8; };

    auto valid = []( const kp::Model3D& m )
    {
        for( uint32_t i : m.indices )
        {
            if( i >= m.vertices.size() )
                return false;
        }

        return m.indices.size() % 3 == 0;
    };

    for( size_t i = 0; i < pack.Items().size(); ++i )
    {
        std::string model;
        kp::Model3D first, second;

        if( !pack.Read( int32_t( i ), model ) || !kp::DecodeModel( model, first ) || !valid( first ) || first.indices.empty() )
        {
            printf( "%s: cannot be read\n", pack.Items()[i].name.c_str() );
            ++bad;
            continue;
        }

        // the triangles again as a converter would deliver them, one part per colour
        std::map<std::array<uint8_t, 4>, kp::ModelPart> parts;

        for( uint32_t k : first.indices )
        {
            const kp::Vertex3&     v = first.vertices[k];
            std::array<uint8_t, 4> color { v.color[0], v.color[1], v.color[2], v.color[3] };
            kp::ModelPart&         part = parts[color];
            std::copy( color.begin(), color.end(), part.color );
            part.corners.insert( part.corners.end(), v.pos, v.pos + 3 );
        }

        std::vector<kp::ModelPart> again;

        for( auto& [color, part] : parts )
            again.push_back( std::move( part ) );

        bool same = kp::DecodeModel( kp::EncodeModel( again ), second ) && valid( second );

        for( int axis = 0; axis < 3 && same; ++axis )
        {
            float step = 2 * std::max( kp::MODEL_STEP, ( first.max[axis] - first.min[axis] ) / 65535 );
            same = std::fabs( first.min[axis] - second.min[axis] ) <= step && std::fabs( first.max[axis] - second.max[axis] ) <= step;
        }

        // joining corners may flatten a few of the thinnest triangles, no more
        same = same && second.indices.size() <= first.indices.size() && second.indices.size() * 100 >= first.indices.size() * 98;

        if( !same )
        {
            printf( "%s: %zu triangles, %zu after a second encoding\n", pack.Items()[i].name.c_str(), first.indices.size() / 3,
                    second.indices.size() / 3 );
            ++bad;
        }

        for( int round = 0; round < 8; ++round )
        {
            std::string broken = model;

            if( round % 4 == 0 )
                broken.resize( random() % broken.size() );
            else
            {
                for( int n = 0; n < round; ++n )
                    broken[random() % broken.size()] = char( random() );
            }

            kp::Model3D out;
            ++damaged;

            if( !kp::DecodeModel( broken, out ) )
                ++refused;
            else if( !valid( out ) )
            {
                printf( "%s: a damaged copy gives invalid triangles\n", pack.Items()[i].name.c_str() );
                ++bad;
            }
        }
    }

    printf( "models=%zu bad=%zu damaged copies=%zu refused=%zu\n", pack.Items().size(), bad, damaged, refused );
    return bad ? 1 : 0;
}


int CheckMesh( const char* aFile )
{
    std::string                text;
    std::vector<kp::ModelPart> parts;

    if( !readFile( std::filesystem::u8path( aFile ), text ) )
    {
        fprintf( stderr, "cannot read %s\n", aFile );
        return 1;
    }

    bool ok = kp::IsVrml( text ) ? kp::ReadVrml( text, parts )
              : kp::IsStl( text ) ? kp::ReadStl( text, parts )
                                  : kp::IsObj( text ) && kp::ReadObj( text, parts );

    if( !ok )
    {
        printf( "nothing to show\n" );
        return 1;
    }

    double lo[3] = { 1e30, 1e30, 1e30 }, hi[3] = { -1e30, -1e30, -1e30 }, volume = 0;
    size_t triangles = 0;

    for( const kp::ModelPart& part : parts )
    {
        for( size_t i = 0; i + 8 < part.corners.size(); i += 9 )
        {
            const float* p = &part.corners[i];
            ++triangles;
            volume += ( double( p[0] ) * ( double( p[4] ) * p[8] - double( p[5] ) * p[7] )
                        + double( p[1] ) * ( double( p[5] ) * p[6] - double( p[3] ) * p[8] )
                        + double( p[2] ) * ( double( p[3] ) * p[7] - double( p[4] ) * p[6] ) ) / 6;

            for( int k = 0; k < 9; ++k )
            {
                lo[k % 3] = std::min( lo[k % 3], double( p[k] ) );
                hi[k % 3] = std::max( hi[k % 3], double( p[k] ) );
            }
        }
    }

    printf( "colours=%zu triangles=%zu volume=%.3f box=%.3f %.3f %.3f %.3f %.3f %.3f\n", parts.size(), triangles, volume,
            lo[0], lo[1], lo[2], hi[0], hi[1], hi[2] );

    // cut off at every length and with wrong characters: it must come back, whatever it says
    static const char odd[] = "{}[]\"#-.0 9eE,\n\\/fvUSEDF\x7f\xff";
    uint32_t          seed = 12345;
    size_t            copies = 0, refused = 0;

    auto random = [&]() { return seed = seed * 1664525u + 1013904223u, seed >> 8; };
    auto check = [&]( const std::string& aText )
    {
        kp::Model3D model;
        ++copies;
        refused += !kp::ConvertModel( aText, model );
    };

    for( size_t n = 0; n < text.size(); n += 1 + text.size() / 4000 )
        check( text.substr( 0, n ) );

    for( int round = 0; round < 4000; ++round )
    {
        std::string broken = text;

        for( int n = 0; n <= round % 4; ++n )
            broken[random() % broken.size()] = odd[random() % ( sizeof( odd ) - 1 )];

        check( broken );
    }

    printf( "damaged copies=%zu refused=%zu\n", copies, refused );
    return 0;
}
