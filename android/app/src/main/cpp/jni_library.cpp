/*
 * Netloom - PCB design for Android
 * Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
 *
 * JNI bindings for the library packs that ship as assets (kp_libpack). The asset is stored
 * uncompressed in the APK, so AAsset_getBuffer maps it and only the pages in use take memory.
 */
#include "jni_util.h"

#include <android/asset_manager_jni.h>

#include <algorithm>
#include <string>
#include <vector>

using namespace jni;

namespace
{

/// An open pack with the asset its bytes live in. Opened once and kept while the app runs.
struct PackAsset
{
    AAsset*     asset = nullptr;
    kp_libpack* pack = nullptr;
};


std::string itemId( const kp_libpack* aPack, int32_t aItem )
{
    return std::string( kp_libpack_library_name( aPack, kp_libpack_item_library( aPack, aItem ) ) ) + ":"
           + kp_libpack_item_name( aPack, aItem );
}

} // namespace


kp_libpack* jni::libpackPtr( jlong aHandle )
{
    PackAsset* box = ptr<PackAsset>( aHandle );
    return box ? box->pack : nullptr;
}


/** Opens the pack stored as asset aPath; 0 when the app was built without it. */
JNI_FN( jlong, libpackOpen )( JNIEnv* aEnv, jclass, jobject aAssets, jstring aPath )
{
    AAssetManager*    manager = AAssetManager_fromJava( aEnv, aAssets );
    const std::string path = fromJString( aEnv, aPath );
    AAsset*           asset = manager ? AAssetManager_open( manager, path.c_str(), AASSET_MODE_BUFFER ) : nullptr;

    if( !asset )
        return 0;

    char        error[512] = "";
    const void* data = AAsset_getBuffer( asset );
    kp_libpack* pack = data ? kp_libpack_open( data, static_cast<size_t>( AAsset_getLength64( asset ) ), error,
                                               sizeof( error ) )
                            : nullptr;

    if( !pack )
    {
        AAsset_close( asset );
        throwNetloom( aEnv, error[0] ? error : "The file could not be opened." );
        return 0;
    }

    return handle( new PackAsset { asset, pack } );
}


/** 3 strings: source, version, licence. */
JNI_FN( jobjectArray, libpackInfo )( JNIEnv* aEnv, jclass, jlong aPack )
{
    const kp_libpack* pack = libpackPtr( aPack );
    return toJStringArray( aEnv, { kp_libpack_source( pack ), kp_libpack_version( pack ), kp_libpack_licence( pack ) } );
}


JNI_FN( jint, libpackItemCount )( JNIEnv*, jclass, jlong aPack )
{
    return kp_libpack_item_count( libpackPtr( aPack ) );
}


JNI_FN( jobjectArray, libpackLibraries )( JNIEnv* aEnv, jclass, jlong aPack )
{
    const kp_libpack*        pack = libpackPtr( aPack );
    const int32_t            count = kp_libpack_library_count( pack );
    std::vector<std::string> names;
    names.reserve( static_cast<size_t>( count ) );

    for( int32_t i = 0; i < count; i++ )
        names.emplace_back( kp_libpack_library_name( pack, i ) );

    return toJStringArray( aEnv, names );
}


/** "Library:Name" of the best matches; aLibrary = -1 searches all libraries. */
JNI_FN( jobjectArray, libpackSearch )( JNIEnv* aEnv, jclass, jlong aPack, jstring aQuery, jint aLibrary, jint aMax )
{
    const kp_libpack*    pack = libpackPtr( aPack );
    const std::string    query = fromJString( aEnv, aQuery );
    const int32_t        max = std::min( std::max( aMax, 0 ), kp_libpack_item_count( pack ) );
    std::vector<int32_t> items( static_cast<size_t>( max ) );

    items.resize( static_cast<size_t>( kp_libpack_search( pack, query.c_str(), aLibrary, items.data(), max ) ) );

    std::vector<std::string> ids;
    ids.reserve( items.size() );

    for( int32_t item : items )
        ids.push_back( itemId( pack, item ) );

    return toJStringArray( aEnv, ids );
}


/** A symbol of a symbol pack, with what it inherits, ready to place; null when the pack does not have it. */
JNI_FN( jbyteArray, libpackSymbol )( JNIEnv* aEnv, jclass, jlong aPack, jstring aId )
{
    const kp_libpack* pack = libpackPtr( aPack );
    const std::string id = fromJString( aEnv, aId );
    size_t            length = 0;
    char*             text = kp_libpack_symbol( pack, kp_libpack_find( pack, id.c_str() ), &length );

    if( !text )
        return nullptr;

    jbyteArray out = toJByteArray( aEnv, text, length );
    kp_libpack_text_free( text );
    return out;
}


/** Units of such a symbol ("A", "B" ...); 0 when it cannot be read. */
JNI_FN( jint, symbolUnitCount )( JNIEnv* aEnv, jclass, jbyteArray aSymbol )
{
    ByteView bytes( aEnv, aSymbol );
    return bytes.empty() ? 0 : kp_symbol_unit_count( bytes.data(), bytes.size() );
}


/** The text of "Library:Name"; null when the pack does not have it. */
JNI_FN( jbyteArray, libpackRead )( JNIEnv* aEnv, jclass, jlong aPack, jstring aId )
{
    const kp_libpack* pack = libpackPtr( aPack );
    const std::string id = fromJString( aEnv, aId );
    size_t            length = 0;
    char*             text = kp_libpack_read( pack, kp_libpack_find( pack, id.c_str() ), &length );

    if( !text )
        return nullptr;

    jbyteArray out = toJByteArray( aEnv, text, length );
    kp_libpack_text_free( text );
    return out;
}
