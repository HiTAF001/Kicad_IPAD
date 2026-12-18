/*
 * Netloom - PCB design for tablets
 * Copyright (C) 2026 Fatih Yenigün
 *
 * This program is free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software Foundation, either
 * version 3 of the License, or (at your option) any later version.
 *
 * See part_models.h.
 */
#include "part_models.h"
#include "mesh_files.h"
#include "scene3d.h"
#include "vrml.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <thread>
#include <zlib.h>

#ifdef NETLOOM_STEP
#include "netloom_step.h"
#endif

namespace kp
{

namespace
{

constexpr char   EMBEDDED[] = "kicad-embed://";
constexpr size_t MAX_UNPACKED = 256u << 20;

// A part is a few pixels to a hand wide on the screen: finer than this is not seen.
constexpr double CHORD = 0.02; // mm
constexpr double ANGLE = 0.40; // radians


/// The formats, the best one to fall back on first: exact shapes and colours, colours, neither.
constexpr std::array<std::string_view, 4> FORMATS { ".step", ".wrl", ".obj", ".stl" };

/// What a file is looked up by: its name in lower case without folder, its ending one of those
/// above; empty when it is none of these formats. Embedded files have a name space of their own.
std::string key( const std::string& aPath, bool aAnyFormat )
{
    bool        embedded = aPath.rfind( EMBEDDED, 0 ) == 0;
    size_t      slash = aPath.find_last_of( "/\\" );
    std::string name = slash == std::string::npos ? aPath : aPath.substr( slash + 1 );

    for( char& c : name )
        c = c >= 'A' && c <= 'Z' ? char( c - 'A' + 'a' ) : c;

    static constexpr std::pair<std::string_view, size_t> ENDINGS[] = {
        { ".step.gz", 0 }, { ".stp.gz", 0 }, { ".stpz", 0 }, { ".step", 0 }, { ".stp", 0 },
        { ".wrl.gz", 1 },  { ".wrz", 1 },    { ".wrl", 1 },  { ".obj", 2 },  { ".stl", 3 } };

    for( const auto& [e, format] : ENDINGS )
    {
        if( name.size() > e.size() && name.compare( name.size() - e.size(), e.size(), e ) == 0 )
        {
            name.resize( name.size() - e.size() );
            return ( embedded ? EMBEDDED : "" ) + name.append( FORMATS[format] );
        }
    }

    // a footprint may ask for another format (IGES ...): a STEP file of the same name is as good
    if( size_t dot = name.rfind( '.' ); aAnyFormat && !embedded && dot != std::string::npos && dot > 0 )
        return name.substr( 0, dot ).append( FORMATS[0] );

    return std::string();
}


/// The place of a key's format in FORMATS.
size_t rankOf( const std::string& aKey )
{
    size_t dot = aKey.rfind( '.' );
    return size_t( std::find( FORMATS.begin(), FORMATS.end(), std::string_view( aKey ).substr( std::min( dot, aKey.size() ) ) )
                   - FORMATS.begin() );
}


/// The keys of the same part in the other formats, the best one first.
std::vector<std::string> otherFormats( const std::string& aKey )
{
    std::vector<std::string> out;
    size_t                   own = rankOf( aKey );

    for( size_t f = 0; f < FORMATS.size() && own < FORMATS.size(); ++f )
    {
        if( f != own )
            out.push_back( aKey.substr( 0, aKey.size() - FORMATS[own].size() ).append( FORMATS[f] ) );
    }

    return out;
}


bool gunzip( std::string_view aData, std::string& aOut )
{
    z_stream z {};

    if( inflateInit2( &z, 15 + 32 ) != Z_OK )
        return false;

    z.next_in = reinterpret_cast<Bytef*>( const_cast<char*>( aData.data() ) );
    z.avail_in = uInt( aData.size() );
    int  state = Z_OK;
    char part[1 << 16];

    while( state == Z_OK && aOut.size() < MAX_UNPACKED )
    {
        z.next_out = reinterpret_cast<Bytef*>( part );
        z.avail_out = sizeof( part );
        state = inflate( &z, Z_NO_FLUSH );
        aOut.append( part, sizeof( part ) - z.avail_out );

        if( z.avail_in == 0 && z.avail_out > 0 )
            break;
    }

    inflateEnd( &z );
    return state == Z_STREAM_END;
}

} // namespace


bool ConvertModel( std::string_view aFile, Model3D& aOut )
{
    std::string unpacked;

    if( aFile.size() > 2 && aFile[0] == '\x1f' && aFile[1] == '\x8b' )
    {
        if( !gunzip( aFile, unpacked ) )
            return false;

        aFile = unpacked;
    }

#ifdef NETLOOM_STEP
    size_t size = 0;

    // everything that KiCad keeps inside a board is packed
    if( uint8_t* inside = ns_unpack( reinterpret_cast<const uint8_t*>( aFile.data() ), aFile.size(), &size ) )
    {
        unpacked.assign( reinterpret_cast<const char*>( inside ), size );
        ns_unpack_free( inside, size );
        aFile = unpacked;
    }
#endif

    struct Reader
    {
        bool ( *isOne )( std::string_view aData );
        bool ( *read )( std::string_view aData, std::vector<ModelPart>& aParts );
    };

    for( const Reader& r : { Reader { IsVrml, ReadVrml }, Reader { IsStl, ReadStl }, Reader { IsObj, ReadObj } } )
    {
        std::vector<ModelPart> soup;

        if( r.isOne( aFile ) )
            return r.read( aFile, soup ) && DecodeModel( EncodeModel( soup ), aOut ) && !aOut.indices.empty();
    }

#ifdef NETLOOM_STEP
    StepModel* step = ns_step_convert( reinterpret_cast<const uint8_t*>( aFile.data() ), aFile.size(), CHORD, ANGLE,
                                       nullptr, 0 );

    if( !step )
        return false;

    std::vector<ModelPart> parts( ns_step_parts( step, nullptr, nullptr ) );

    for( size_t i = 0; i < parts.size(); ++i )
    {
        size_t count = 0;

        if( const float* corners = ns_step_part( step, i, parts[i].color, &count ) )
            parts[i].corners.assign( corners, corners + count );
    }

    ns_step_free( step );

    // the codec joins the corners and makes the normals
    return DecodeModel( EncodeModel( parts ), aOut ) && !aOut.indices.empty();
#else
    return false;
#endif
}


int PartModels::Update( const Board& aBoard, const LibPack* aPack )
{
    struct Job
    {
        const EmbeddedModel* from;
        Entry*               to;
        bool                 ok = false;
    };

    std::lock_guard<std::mutex>                 lock( m_mutex );
    std::map<std::string, const EmbeddedModel*> embedded;
    std::vector<Job>                            jobs;
    int                                         wanted = 0;

    for( const EmbeddedModel& m : aBoard.embeddedModels )
        embedded.emplace( key( EMBEDDED + m.name, false ), &m );

    for( const Footprint& fp : aBoard.footprints )
    {
        for( const ModelRef& ref : fp.models )
        {
            // a model of the project wins over KiCad's of the same name: it may be another part
            if( ref.hidden || ( aPack && FindLibraryModel( *aPack, ref.path ) >= 0 ) )
                continue;

            std::string k = key( ref.path, true );

            if( k.empty() )
                continue;

            auto [it, added] = m_entries.try_emplace( k );

            if( !added )
                continue;

            if( auto file = embedded.find( k ); file != embedded.end() )
                jobs.push_back( { file->second, &it->second } );
            else if( k.rfind( EMBEDDED, 0 ) == 0 )
                it->second.state = State::ABSENT; // its data is missing
        }
    }

    // the large ones first, so that no thread is left alone with one at the end
    std::sort( jobs.begin(), jobs.end(),
               []( const Job& a, const Job& b ) { return a.from->data.size() > b.from->data.size(); } );

    std::atomic<size_t> next { 0 };

    auto work = [&]
    {
        for( size_t i = next++; i < jobs.size(); i = next++ )
        {
            try
            {
                jobs[i].ok = ConvertModel( jobs[i].from->data, jobs[i].to->model );
            }
            catch( const std::exception& )
            {
                // out of memory: the part stays a box
            }
        }
    };

    size_t count = std::min<size_t>( { jobs.size(), 4, std::max( 1u, std::thread::hardware_concurrency() ) } );
    std::vector<std::thread> threads;

    for( size_t i = 1; i < count; ++i )
        threads.emplace_back( work );

    work();

    for( std::thread& t : threads )
        t.join();

    for( const Job& j : jobs )
        j.to->state = j.ok ? State::READY : State::ABSENT;

    for( const auto& [name, e] : m_entries )
        wanted += e.state == State::WANTED;

    return wanted;
}


bool PartModels::Wants( const std::string& aFilePath ) const
{
    std::lock_guard<std::mutex> lock( m_mutex );
    std::string                 k = key( aFilePath, false );

    if( auto it = m_entries.find( k ); it != m_entries.end() )
        return it->second.state == State::WANTED;

    for( const std::string& other : otherFormats( k ) )
    {
        if( auto it = m_entries.find( other ); it != m_entries.end() && it->second.state == State::WANTED )
            return rankOf( k ) < it->second.spareRank;
    }

    return false;
}


bool PartModels::Add( const std::string& aFilePath, std::string_view aData )
{
    std::string k = key( aFilePath, false );

    {
        std::lock_guard<std::mutex> lock( m_mutex );

        if( !m_entries.count( k ) )
        {
            for( const std::string& other : otherFormats( k ) )
            {
                auto it = m_entries.find( other );

                if( it == m_entries.end() || it->second.state != State::WANTED )
                    continue;

                it->second.spare = aData;
                it->second.spareRank = rankOf( k );
                break;
            }

            return false;
        }
    }

    Model3D model;

    if( !ConvertModel( aData, model ) )
        return false; // the other format may be better

    std::lock_guard<std::mutex> lock( m_mutex );
    Entry&                      e = m_entries[k];

    // not there twice: a scene may be reading the first one
    if( e.state == State::WANTED )
    {
        e.model = std::move( model );
        e.state = State::READY;
        e.spare = std::string();
    }

    return true;
}


void PartModels::SearchDone()
{
    std::vector<std::pair<Entry*, std::string>> spares;

    {
        std::lock_guard<std::mutex> lock( m_mutex );

        for( auto& [name, e] : m_entries )
        {
            if( e.state == State::WANTED && !e.spare.empty() )
                spares.emplace_back( &e, std::move( e.spare ) );
            else if( e.state == State::WANTED )
                e.state = State::ABSENT;
        }
    }

    for( auto& [e, data] : spares )
    {
        Model3D model;
        bool    ok = false;

        try
        {
            ok = ConvertModel( data, model );
        }
        catch( const std::exception& )
        {
            // out of memory: the part stays a box
        }

        data = std::string();
        std::lock_guard<std::mutex> lock( m_mutex );

        if( e->state == State::WANTED )
        {
            e->model = std::move( model );
            e->state = ok ? State::READY : State::ABSENT;
        }
    }
}


const Model3D* PartModels::Find( const std::string& aModelPath ) const
{
    std::lock_guard<std::mutex> lock( m_mutex );
    std::string                 k = key( aModelPath, true );

    auto                        ready = [&]( const std::string& aName ) -> const Model3D*
    {
        auto it = m_entries.find( aName );
        return it != m_entries.end() && it->second.state == State::READY ? &it->second.model : nullptr;
    };

    if( const Model3D* model = ready( k ) )
        return model;

    for( const std::string& other : otherFormats( k ) )
    {
        if( const Model3D* model = ready( other ) )
            return model;
    }

    return nullptr;
}

} // namespace kp
