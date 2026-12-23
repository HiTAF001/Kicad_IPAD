/*
 * Netloom - PCB design for Android
 * Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
 *
 * JNI bindings for board loading, queries, picking and the OpenGL ES renderer.
 */
#include "board_renderer.h"
#include "jni_util.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace jni;


JNI_FN( jstring, coreVersion )( JNIEnv* aEnv, jclass )
{
    return toJString( aEnv, kp_core_version() );
}


JNI_FN( void, setTranslations )( JNIEnv* aEnv, jclass, jobjectArray aKeys, jobjectArray aValues )
{
    const std::vector<std::string> keys = fromJStringArray( aEnv, aKeys );
    const std::vector<std::string> values = fromJStringArray( aEnv, aValues );
    const size_t                   count = std::min( keys.size(), values.size() );

    if( count == 0 )
    {
        kp_set_translations( nullptr, nullptr, 0 );
        return;
    }

    std::vector<const char*> keyPtrs( count );
    std::vector<const char*> valPtrs( count );

    for( size_t i = 0; i < count; i++ )
    {
        keyPtrs[i] = keys[i].c_str();
        valPtrs[i] = values[i].c_str();
    }

    kp_set_translations( keyPtrs.data(), valPtrs.data(), static_cast<int32_t>( count ) );
}


JNI_FN( jboolean, dataIsSchematic )( JNIEnv* aEnv, jclass, jbyteArray aData )
{
    ByteView bytes( aEnv, aData );
    return !bytes.empty() && kp_data_is_schematic( bytes.data(), bytes.size() ) != 0 ? JNI_TRUE : JNI_FALSE;
}


JNI_FN( jboolean, dataIsFab )( JNIEnv* aEnv, jclass, jbyteArray aData )
{
    ByteView bytes( aEnv, aData );
    return !bytes.empty() && kp_data_is_fab( bytes.data(), bytes.size() ) != 0 ? JNI_TRUE : JNI_FALSE;
}


JNI_FN( jint, dataEagleKind )( JNIEnv* aEnv, jclass, jbyteArray aData )
{
    ByteView bytes( aEnv, aData );
    return bytes.empty() ? KP_EAGLE_NONE : kp_data_eagle_kind( bytes.data(), bytes.size() );
}


JNI_FN( jlong, loadBoard )( JNIEnv* aEnv, jclass, jbyteArray aBytes )
{
    ByteView  bytes( aEnv, aBytes );
    char      error[1024] = "";
    kp_board* b = bytes.empty() ? nullptr : kp_board_load( bytes.data(), bytes.size(), error, sizeof( error ) );
    return wrap( aEnv, b, error );
}


JNI_FN( jlong, loadSchematic )( JNIEnv* aEnv, jclass, jobjectArray aNames, jobjectArray aDatas, jint aRoot,
                                jint aSheet )
{
    FileSet files( aEnv, aNames, aDatas );

    if( !files.get() )
    {
        throwNetloom( aEnv, "Out of memory." );
        return 0;
    }

    const int32_t root = aRoot >= 0 ? aRoot : kp_sch_guess_root( files.get() );

    if( root < 0 )
    {
        throwNetloom( aEnv, "No schematic file was found." );
        return 0;
    }

    char      error[1024] = "";
    kp_board* b = kp_board_load_sch( files.get(), root, aSheet, error, sizeof( error ) );
    return wrap( aEnv, b, error );
}


JNI_FN( jlong, loadFab )( JNIEnv* aEnv, jclass, jobjectArray aNames, jobjectArray aDatas )
{
    FileSet files( aEnv, aNames, aDatas );

    if( !files.get() )
    {
        throwNetloom( aEnv, "Out of memory." );
        return 0;
    }

    char      error[1024] = "";
    kp_board* b = kp_board_load_fab( files.get(), error, sizeof( error ) );
    return wrap( aEnv, b, error, "The files could not be opened." );
}


JNI_FN( jlong, footprintPreview )( JNIEnv* aEnv, jclass, jbyteArray aBytes )
{
    ByteView  bytes( aEnv, aBytes );
    char      error[1024] = "";
    kp_board* b = bytes.empty() ? nullptr : kp_footprint_preview( bytes.data(), bytes.size(), error, sizeof( error ) );
    return wrap( aEnv, b, error );
}


JNI_FN( jlong, symbolPreview )( JNIEnv* aEnv, jclass, jbyteArray aBytes )
{
    ByteView  bytes( aEnv, aBytes );
    char      error[1024] = "";
    kp_board* b = bytes.empty() ? nullptr : kp_symbol_preview( bytes.data(), bytes.size(), error, sizeof( error ) );
    return wrap( aEnv, b, error );
}


JNI_FN( jlong, openSheet )( JNIEnv* aEnv, jclass, jlong aBoard, jint aSheet )
{
    kp_board* src = boardPtr( aBoard );
    char      error[512] = "";
    kp_board* b = src ? kp_board_sch_open_sheet( src, aSheet, error, sizeof( error ) ) : nullptr;
    return wrap( aEnv, b, error, "The sheet could not be opened." );
}


JNI_FN( void, freeBoard )( JNIEnv*, jclass, jlong aBoard )
{
    delete ptr<BoardPtr>( aBoard );
}


JNI_FN( jboolean, boardIsBlank )( JNIEnv*, jclass, jlong aBoard )
{
    const kp_board* b = boardPtr( aBoard );
    return b && kp_board_is_blank( b ) ? JNI_TRUE : JNI_FALSE;
}


JNI_FN( jint, boardKind )( JNIEnv*, jclass, jlong aBoard )
{
    const kp_board* b = boardPtr( aBoard );
    return b ? kp_board_kind( b ) : KP_KIND_PCB;
}


/**
 * All 23 fields of kp_stats in declaration order:
 * 0 footprints, 1 pads, 2 tracks, 3 arcs, 4 vias, 5 zones, 6 keepouts, 7 nets,
 * 8 copper_layers, 9 graphics, 10 texts, 11 holes, 12 width_mm, 13 height_mm,
 * 14 thickness_mm, 15 file_version, 16 warning_count, 17 vertex_count,
 * 18 triangle_count, 19 parse_ms, 20 mesh_ms, 21 unconnected, 22 conn_ms.
 */
JNI_FN( jdoubleArray, boardStats )( JNIEnv* aEnv, jclass, jlong aBoard )
{
    const kp_board* b = boardPtr( aBoard );
    kp_stats        s = {};

    if( b )
        kp_board_stats( b, &s );

    const double out[23] = {
        static_cast<double>( s.footprints ),     static_cast<double>( s.pads ),
        static_cast<double>( s.tracks ),         static_cast<double>( s.arcs ),
        static_cast<double>( s.vias ),           static_cast<double>( s.zones ),
        static_cast<double>( s.keepouts ),       static_cast<double>( s.nets ),
        static_cast<double>( s.copper_layers ),  static_cast<double>( s.graphics ),
        static_cast<double>( s.texts ),          static_cast<double>( s.holes ),
        s.width_mm,                              s.height_mm,
        s.thickness_mm,                          static_cast<double>( s.file_version ),
        static_cast<double>( s.warning_count ),  static_cast<double>( s.vertex_count ),
        static_cast<double>( s.triangle_count ), s.parse_ms,
        s.mesh_ms,                               static_cast<double>( s.unconnected ),
        s.conn_ms
    };

    return toJDoubleArray( aEnv, out, 23 );
}


/** The 6 KP_STR_* board metadata strings: generator, generatorVersion, title, revision, company, date. */
JNI_FN( jobjectArray, boardStrings )( JNIEnv* aEnv, jclass, jlong aBoard )
{
    const kp_board*          b = boardPtr( aBoard );
    std::vector<std::string> out( 6 );

    if( b )
    {
        for( int32_t k = 0; k < 6; k++ )
        {
            const char* s = kp_board_string( b, k );
            out[static_cast<size_t>( k )] = s ? s : "";
        }
    }

    return toJStringArray( aEnv, out );
}


JNI_FN( jobjectArray, boardWarnings )( JNIEnv* aEnv, jclass, jlong aBoard )
{
    const kp_board*          b = boardPtr( aBoard );
    std::vector<std::string> out;

    if( b )
    {
        kp_stats s = {};
        kp_board_stats( b, &s );

        if( s.warning_count > 0 )
        {
            out.reserve( static_cast<size_t>( s.warning_count ) );

            for( int32_t i = 0; i < s.warning_count; i++ )
            {
                const char* w = kp_board_warning( b, i );
                out.emplace_back( w ? w : "" );
            }
        }
    }

    return toJStringArray( aEnv, out );
}


/**
 * 10 ints per slot:
 * 0 kind, 1 side, 2 sort_front, 3 sort_back, 4 default_visible, 5 hasContent (0/1),
 * 6 parent_slot, 7 view_side, 8 board layer, 9 colour as ARGB int.
 */
JNI_FN( jintArray, slotInfo )( JNIEnv* aEnv, jclass, jlong aBoard )
{
    const kp_board*      b = boardPtr( aBoard );
    std::vector<int32_t> out;

    if( b )
    {
        const int32_t count = kp_board_slot_count( b );
        out.reserve( static_cast<size_t>( std::max( count, 0 ) ) * 10 );

        for( int32_t i = 0; i < count; i++ )
        {
            kp_slot_info info = {};
            kp_board_slot_info( b, i, &info );
            out.push_back( info.kind );
            out.push_back( info.side );
            out.push_back( info.sort_front );
            out.push_back( info.sort_back );
            out.push_back( info.default_visible );
            out.push_back( info.index_count > 0 ? 1 : 0 );
            out.push_back( info.parent_slot );
            out.push_back( info.view_side );
            out.push_back( kp_board_slot_layer( b, i ) );
            out.push_back( argb( info.r, info.g, info.b, info.a ) );
        }
    }

    return toJIntArray( aEnv, out );
}


/** 2 strings per slot: canonical name, display name. */
JNI_FN( jobjectArray, slotNames )( JNIEnv* aEnv, jclass, jlong aBoard )
{
    const kp_board*          b = boardPtr( aBoard );
    std::vector<std::string> out;

    if( b )
    {
        const int32_t count = kp_board_slot_count( b );
        out.reserve( static_cast<size_t>( std::max( count, 0 ) ) * 2 );

        for( int32_t i = 0; i < count; i++ )
        {
            const char* name = kp_board_slot_name( b, i );
            const char* display = kp_board_slot_display( b, i );
            out.emplace_back( name ? name : "" );
            out.emplace_back( display ? display : "" );
        }
    }

    return toJStringArray( aEnv, out );
}


/** Canvas colour as 4 floats: r, g, b, a. */
JNI_FN( jfloatArray, background )( JNIEnv* aEnv, jclass, jlong aBoard )
{
    const kp_board* b = boardPtr( aBoard );
    float           rgba[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

    if( b )
        kp_board_background( b, rgba );

    return toJFloatArray( aEnv, rgba, 4 );
}


/** Board bounds as 4 doubles: minX, minY, maxX, maxY. */
JNI_FN( jdoubleArray, boardBounds )( JNIEnv* aEnv, jclass, jlong aBoard )
{
    const kp_board* b = boardPtr( aBoard );
    double          bounds[4] = { 0.0, 0.0, 0.0, 0.0 };

    if( b )
        kp_board_bounds( b, &bounds[0], &bounds[1], &bounds[2], &bounds[3] );

    return toJDoubleArray( aEnv, bounds, 4 );
}


/** Axis-aligned extent of the drawn mesh (default-visible layers) as 4 doubles, or null if empty. */
JNI_FN( jdoubleArray, meshBounds )( JNIEnv* aEnv, jclass, jlong aBoard )
{
    const kp_board* b = boardPtr( aBoard );

    if( !b )
        return nullptr;

    size_t          floats = 0, indexCount = 0;
    const float*    vertices = kp_board_vertices( b, &floats );
    const uint32_t* indices = kp_board_indices( b, &indexCount );
    const size_t    vertexCount = floats / 2;

    if( !vertices || vertexCount == 0 )
        return nullptr;

    const int32_t             slotCount = kp_board_slot_count( b );
    std::vector<kp_slot_info> slots( static_cast<size_t>( std::max( slotCount, 0 ) ) );

    for( int32_t i = 0; i < slotCount; i++ )
        kp_board_slot_info( b, i, &slots[static_cast<size_t>( i )] );

    auto slotVisible = [&]( int32_t aSlot ) -> bool
    {
        if( aSlot < 0 || aSlot >= slotCount )
            return false;

        const kp_slot_info& s = slots[static_cast<size_t>( aSlot )];

        if( s.parent_slot >= 0 && s.parent_slot < slotCount )
            return slots[static_cast<size_t>( s.parent_slot )].default_visible != 0 && s.view_side >= 0;

        return s.default_visible != 0;
    };

    bool   hasPoint = false;
    double minX = 0.0, minY = 0.0, maxX = 0.0, maxY = 0.0;

    auto includeVertex = [&]( size_t aVertex )
    {
        if( aVertex >= vertexCount )
            return;

        const double x = vertices[aVertex * 2];
        const double y = vertices[aVertex * 2 + 1];

        if( !std::isfinite( x ) || !std::isfinite( y ) )
            return;

        if( !hasPoint )
        {
            minX = maxX = x;
            minY = maxY = y;
            hasPoint = true;
        }
        else
        {
            if( x < minX )
                minX = x;
            else if( x > maxX )
                maxX = x;

            if( y < minY )
                minY = y;
            else if( y > maxY )
                maxY = y;
        }
    };

    if( indices && indexCount > 0 )
    {
        const int32_t groupCount = kp_board_group_count( b );

        for( int32_t gi = 0; gi < groupCount; gi++ )
        {
            kp_group g = {};
            kp_board_group( b, gi, &g );

            if( !slotVisible( g.slot ) || g.index_count == 0 )
                continue;

            const size_t start = static_cast<size_t>( g.index_start );
            const size_t end = std::min( indexCount, start + static_cast<size_t>( g.index_count ) );

            for( size_t i = start; i < end; i++ )
                includeVertex( indices[i] );
        }
    }

    if( !hasPoint )
    {
        for( size_t v = 0; v < vertexCount; v++ )
            includeVertex( v );
    }

    if( !hasPoint )
        return nullptr;

    const double out[4] = { minX, minY, maxX, maxY };
    return toJDoubleArray( aEnv, out, 4 );
}


/** Vertex and index buffer byte sizes of a board's mesh as 2 longs [vertexBytes, indexBytes]. */
JNI_FN( jlongArray, boardMeshBytes )( JNIEnv* aEnv, jclass, jlong aBoard )
{
    const kp_board* b = boardPtr( aBoard );
    jlong           out[2] = { 0, 0 };

    if( b )
    {
        size_t floats = 0, indices = 0;
        kp_board_vertices( b, &floats );
        kp_board_indices( b, &indices );
        out[0] = static_cast<jlong>( floats ) * static_cast<jlong>( sizeof( float ) );
        out[1] = static_cast<jlong>( indices ) * static_cast<jlong>( sizeof( uint32_t ) );
    }

    jlongArray arr = aEnv->NewLongArray( 2 );

    if( arr )
        aEnv->SetLongArrayRegion( arr, 0, 2, out );

    return arr;
}


/** 2 strings per footprint: reference, value. */
JNI_FN( jobjectArray, footprintTexts )( JNIEnv* aEnv, jclass, jlong aBoard )
{
    const kp_board*          b = boardPtr( aBoard );
    std::vector<std::string> out;

    if( b )
    {
        const int32_t count = kp_board_footprint_count( b );
        out.reserve( static_cast<size_t>( std::max( count, 0 ) ) * 2 );

        for( int32_t i = 0; i < count; i++ )
        {
            const char* ref = kp_board_footprint_ref( b, i );
            const char* val = kp_board_footprint_value( b, i );
            out.emplace_back( ref ? ref : "" );
            out.emplace_back( val ? val : "" );
        }
    }

    return toJStringArray( aEnv, out );
}


/** 2 ints per footprint: back (0/1), pad count. */
JNI_FN( jintArray, footprintNumbers )( JNIEnv* aEnv, jclass, jlong aBoard )
{
    const kp_board*      b = boardPtr( aBoard );
    std::vector<int32_t> out;

    if( b )
    {
        const int32_t count = kp_board_footprint_count( b );
        out.reserve( static_cast<size_t>( std::max( count, 0 ) ) * 2 );

        for( int32_t i = 0; i < count; i++ )
        {
            out.push_back( kp_board_footprint_back( b, i ) );
            out.push_back( kp_board_footprint_pad_count( b, i ) );
        }
    }

    return toJIntArray( aEnv, out );
}


/** 3 doubles (x, y, angle) or null if invalid. */
JNI_FN( jdoubleArray, footprintPose )( JNIEnv* aEnv, jclass, jlong aBoard, jint aIndex )
{
    const kp_board* b = boardPtr( aBoard );

    if( !b )
        return nullptr;

    double pose[3] = {};

    if( kp_board_footprint_pose( b, aIndex, &pose[0], &pose[1], &pose[2] ) == 0 )
        return nullptr;

    return toJDoubleArray( aEnv, pose, 3 );
}


JNI_FN( jobjectArray, netNames )( JNIEnv* aEnv, jclass, jlong aBoard )
{
    const kp_board*          b = boardPtr( aBoard );
    std::vector<std::string> out;

    if( b )
    {
        const int32_t count = kp_board_net_count( b );
        out.reserve( static_cast<size_t>( std::max( count, 0 ) ) );

        for( int32_t i = 0; i < count; i++ )
        {
            const char* name = kp_board_net_name( b, i );
            out.emplace_back( name ? name : "" );
        }
    }

    return toJStringArray( aEnv, out );
}


JNI_FN( jint, netPadCount )( JNIEnv*, jclass, jlong aBoard, jint aNet )
{
    const kp_board* b = boardPtr( aBoard );
    return b ? kp_board_net_pad_count( b, aNet ) : 0;
}


/** 3 ints per sheet (parent, sheet_item, depth), followed by the current sheet index as last element. */
JNI_FN( jintArray, sheetInfo )( JNIEnv* aEnv, jclass, jlong aBoard )
{
    const kp_board*      b = boardPtr( aBoard );
    std::vector<int32_t> out;

    if( b )
    {
        const int32_t count = kp_sch_sheet_count( b );
        out.reserve( static_cast<size_t>( std::max( count, 0 ) ) * 3 + 1 );

        for( int32_t i = 0; i < count; i++ )
        {
            kp_sheet_info info = {};
            kp_sch_sheet_info( b, i, &info );
            out.push_back( info.parent );
            out.push_back( info.sheet_item );
            out.push_back( info.depth );
        }

        out.push_back( kp_sch_current_sheet( b ) );
    }
    else
    {
        out.push_back( 0 );
    }

    return toJIntArray( aEnv, out );
}


/** 3 strings per sheet: name, page, file. */
JNI_FN( jobjectArray, sheetTexts )( JNIEnv* aEnv, jclass, jlong aBoard )
{
    const kp_board*          b = boardPtr( aBoard );
    std::vector<std::string> out;

    if( b )
    {
        const int32_t count = kp_sch_sheet_count( b );
        out.reserve( static_cast<size_t>( std::max( count, 0 ) ) * 3 );

        for( int32_t i = 0; i < count; i++ )
        {
            const char* name = kp_sch_sheet_name( b, i );
            const char* page = kp_sch_sheet_page( b, i );
            const char* file = kp_sch_sheet_file( b, i );
            out.emplace_back( name ? name : "" );
            out.emplace_back( page ? page : "" );
            out.emplace_back( file ? file : "" );
        }
    }

    return toJStringArray( aEnv, out );
}


JNI_FN( jobjectArray, missingSheetFiles )( JNIEnv* aEnv, jclass, jlong aBoard )
{
    const kp_board*          b = boardPtr( aBoard );
    std::vector<std::string> out;

    if( b )
    {
        const int32_t count = kp_sch_missing_count( b );
        out.reserve( static_cast<size_t>( std::max( count, 0 ) ) );

        for( int32_t i = 0; i < count; i++ )
        {
            const char* f = kp_sch_missing_file( b, i );
            out.emplace_back( f ? f : "" );
        }
    }

    return toJStringArray( aEnv, out );
}


JNI_FN( jint, sheetForItem )( JNIEnv*, jclass, jlong aBoard, jint aSheetItem )
{
    const kp_board* b = boardPtr( aBoard );
    return b ? kp_sch_sheet_for_item( b, aSheetItem ) : -1;
}


JNI_FN( jintArray, netSheets )( JNIEnv* aEnv, jclass, jlong aBoard, jint aNet )
{
    const kp_board*      b = boardPtr( aBoard );
    std::vector<int32_t> out;

    if( b )
    {
        const int32_t count = kp_sch_net_sheets( b, aNet, nullptr, 0 );

        if( count > 0 )
        {
            out.resize( static_cast<size_t>( count ) );
            const int32_t written = kp_sch_net_sheets( b, aNet, out.data(), count );
            out.resize( static_cast<size_t>( std::clamp( written, 0, count ) ) );
        }
    }

    return toJIntArray( aEnv, out );
}


/** 2 ints per symbol across the schematic hierarchy: sheet, index. */
JNI_FN( jintArray, symbolNumbers )( JNIEnv* aEnv, jclass, jlong aBoard )
{
    const kp_board*      b = boardPtr( aBoard );
    std::vector<int32_t> out;

    if( b )
    {
        const int32_t count = kp_sch_symbol_count( b );
        out.reserve( static_cast<size_t>( std::max( count, 0 ) ) * 2 );

        for( int32_t i = 0; i < count; i++ )
        {
            int32_t     sheet = -1, index = -1;
            const char* ref = nullptr;
            const char* val = nullptr;
            kp_sch_symbol_entry( b, i, &sheet, &index, &ref, &val );
            out.push_back( sheet );
            out.push_back( index );
        }
    }

    return toJIntArray( aEnv, out );
}


/** 2 strings per symbol across the schematic hierarchy: reference, value. */
JNI_FN( jobjectArray, symbolTexts )( JNIEnv* aEnv, jclass, jlong aBoard )
{
    const kp_board*          b = boardPtr( aBoard );
    std::vector<std::string> out;

    if( b )
    {
        const int32_t count = kp_sch_symbol_count( b );
        out.reserve( static_cast<size_t>( std::max( count, 0 ) ) * 2 );

        for( int32_t i = 0; i < count; i++ )
        {
            int32_t     sheet = -1, index = -1;
            const char* ref = nullptr;
            const char* val = nullptr;
            const int   ok = kp_sch_symbol_entry( b, i, &sheet, &index, &ref, &val );
            out.emplace_back( ok && ref ? ref : "" );
            out.emplace_back( ok && val ? val : "" );
        }
    }

    return toJStringArray( aEnv, out );
}


/** Up to 16 picked items, 5 ints each: type, index, footprint, net, layer. */
JNI_FN( jintArray, pick )( JNIEnv* aEnv, jclass, jlong aBoard, jdouble aX, jdouble aY, jdouble aTolerance,
                           jbyteArray aVisible, jint aHiddenKinds, jboolean aFlipped )
{
    const kp_board* b = boardPtr( aBoard );

    if( !b )
        return toJIntArray( aEnv, nullptr, 0 );

    const std::vector<uint8_t> vis = fromJByteArrayU8( aEnv, aVisible );
    kp_item                    out[16] = {};
    const int32_t              n = kp_board_pick( b, aX, aY, aTolerance, vis.data(), static_cast<int32_t>( vis.size() ),
                                                  static_cast<uint32_t>( aHiddenKinds ), aFlipped ? 1 : 0, out, 16 );
    return writeItems( aEnv, out, static_cast<size_t>( std::clamp( n, 0, 16 ) ) );
}


/** Nearest pad/via centre as 2 doubles (x, y), or null if none within tolerance. */
JNI_FN( jdoubleArray, snap )( JNIEnv* aEnv, jclass, jlong aBoard, jdouble aX, jdouble aY, jdouble aTolerance,
                              jbyteArray aVisible )
{
    const kp_board* b = boardPtr( aBoard );

    if( !b )
        return nullptr;

    const std::vector<uint8_t> vis = fromJByteArrayU8( aEnv, aVisible );
    double                     pt[2] = {};

    if( kp_board_snap( b, aX, aY, aTolerance, vis.data(), static_cast<int32_t>( vis.size() ), &pt[0], &pt[1] ) == 0 )
        return nullptr;

    return toJDoubleArray( aEnv, pt, 2 );
}


JNI_FN( jstring, itemInfo )( JNIEnv* aEnv, jclass, jlong aBoard, jintArray aItem )
{
    kp_board* b = boardPtr( aBoard );
    kp_item   item = {};

    if( !b || !readItem( aEnv, aItem, item ) )
        return toJString( aEnv, "" );

    return toJString( aEnv, kp_board_item_info( b, &item ) );
}


/** Schematic: a field of a symbol on the board's sheet as KiCad shows it ("" if it has none). */
JNI_FN( jstring, symbolField )( JNIEnv* aEnv, jclass, jlong aBoard, jint aSymbol, jstring aName )
{
    kp_board*         b = boardPtr( aBoard );
    const std::string name = fromJString( aEnv, aName );
    return toJString( aEnv, b ? kp_board_symbol_field( b, aSymbol, name.c_str() ) : "" );
}


JNI_FN( jstring, netInfo )( JNIEnv* aEnv, jclass, jlong aBoard, jint aNet )
{
    kp_board* b = boardPtr( aBoard );
    return toJString( aEnv, b ? kp_board_net_info( b, aNet ) : "" );
}


/** Bounds of an item or whole net as 4 doubles (minX, minY, maxX, maxY), or null if empty. */
JNI_FN( jdoubleArray, itemBounds )( JNIEnv* aEnv, jclass, jlong aBoard, jintArray aItem, jboolean aWholeNet )
{
    const kp_board* b = boardPtr( aBoard );
    kp_item         item = {};

    if( !b || !readItem( aEnv, aItem, item ) )
        return nullptr;

    double bounds[4] = {};

    if( kp_board_item_bounds( b, &item, aWholeNet ? 1 : 0, &bounds[0], &bounds[1], &bounds[2], &bounds[3] ) == 0 )
        return nullptr;

    return toJDoubleArray( aEnv, bounds, 4 );
}


JNI_FN( jdouble, trackWidth )( JNIEnv* aEnv, jclass, jlong aBoard, jintArray aItem )
{
    const kp_board* b = boardPtr( aBoard );
    kp_item         item = {};

    if( !b || !readItem( aEnv, aItem, item ) )
        return 0.0;

    return kp_board_track_width( b, &item );
}


/** Via geometry as 2 doubles (size, drill), or null if invalid. */
JNI_FN( jdoubleArray, viaGeometry )( JNIEnv* aEnv, jclass, jlong aBoard, jint aIndex )
{
    const kp_board* b = boardPtr( aBoard );

    if( !b )
        return nullptr;

    double geom[2] = {};

    if( kp_board_via_geometry( b, aIndex, &geom[0], &geom[1] ) == 0 )
        return nullptr;

    return toJDoubleArray( aEnv, geom, 2 );
}


JNI_FN( jint, airwireCount )( JNIEnv*, jclass, jlong aBoard )
{
    const kp_board* b = boardPtr( aBoard );
    return b ? kp_board_airwire_count( b ) : 0;
}


JNI_FN( jint, netFind )( JNIEnv* aEnv, jclass, jlong aBoard, jstring aName )
{
    const kp_board* b = boardPtr( aBoard );

    if( !b )
        return -1;

    const std::string name = fromJString( aEnv, aName );
    return kp_board_net_find( b, name.c_str() );
}


JNI_FN( jint, slotForLayer )( JNIEnv*, jclass, jlong aBoard, jint aLayer )
{
    const kp_board* b = boardPtr( aBoard );
    return b ? kp_board_layer_slot( b, aLayer ) : -1;
}


// ---- OpenGL ES renderer ------------------------------------------------------------------

JNI_FN( jlong, rendererCreate )( JNIEnv*, jclass )
{
    return handle( new BoardRenderer() );
}


JNI_FN( void, rendererFree )( JNIEnv*, jclass, jlong aRenderer )
{
    delete ptr<BoardRenderer>( aRenderer );
}


JNI_FN( void, rendererSetBoard )( JNIEnv*, jclass, jlong aRenderer, jlong aBoard )
{
    if( auto* r = ptr<BoardRenderer>( aRenderer ) )
        r->setBoard( boardShared( aBoard ) );
}


JNI_FN( void, rendererSetView )( JNIEnv* aEnv, jclass, jlong aRenderer, jbyteArray aVisible, jint aHiddenKinds,
                                 jboolean aRatsnest, jboolean aFlipped )
{
    if( auto* r = ptr<BoardRenderer>( aRenderer ) )
        r->setView( fromJByteArrayU8( aEnv, aVisible ), static_cast<uint32_t>( aHiddenKinds ), aRatsnest != 0,
                    aFlipped != 0 );
}


JNI_FN( void, rendererSetHighlight )( JNIEnv* aEnv, jclass, jlong aRenderer, jintArray aItem, jboolean aWholeNet )
{
    auto* r = ptr<BoardRenderer>( aRenderer );

    if( !r )
        return;

    // one item or several (5 ints each)
    const std::vector<kp_item> items = aItem ? readItems( aEnv, aItem ) : std::vector<kp_item>();

    if( !items.empty() )
        r->setHighlight( items.data(), static_cast<int>( items.size() ), aWholeNet != 0 );
    else
        r->setHighlight( nullptr, 0, false );
}


JNI_FN( void, rendererSetOffset )( JNIEnv*, jclass, jlong aRenderer, jdouble aX, jdouble aY )
{
    if( auto* r = ptr<BoardRenderer>( aRenderer ) )
        r->setHighlightOffset( aX, aY );
}


/**
 * 12 doubles per overlay shape:
 * 0 type, 1 inDp (0/1), 2 r, 3 g, 4 b, 5 a, 6 ax, 7 ay, 8 bx, 9 by, 10 width, 11 extra.
 */
JNI_FN( void, rendererSetOverlay )( JNIEnv* aEnv, jclass, jlong aRenderer, jdoubleArray aShapes )
{
    auto* r = ptr<BoardRenderer>( aRenderer );

    if( !r )
        return;

    const std::vector<double> raw = fromJDoubleArray( aEnv, aShapes );
    const size_t              count = raw.size() / 12;
    std::vector<OverlayShape> shapes;
    shapes.reserve( count );

    for( size_t i = 0; i < count; i++ )
    {
        const size_t base = i * 12;
        OverlayShape s;
        s.type = static_cast<int>( raw[base] );
        s.inDp = raw[base + 1] != 0.0;
        s.color[0] = static_cast<float>( raw[base + 2] );
        s.color[1] = static_cast<float>( raw[base + 3] );
        s.color[2] = static_cast<float>( raw[base + 4] );
        s.color[3] = static_cast<float>( raw[base + 5] );
        s.ax = raw[base + 6];
        s.ay = raw[base + 7];
        s.bx = raw[base + 8];
        s.by = raw[base + 9];
        s.width = raw[base + 10];
        s.extra = raw[base + 11];
        shapes.push_back( s );
    }

    r->setOverlay( std::move( shapes ) );
}


JNI_FN( void, rendererSurfaceCreated )( JNIEnv*, jclass, jlong aRenderer )
{
    if( auto* r = ptr<BoardRenderer>( aRenderer ) )
        r->surfaceCreated();
}


JNI_FN( jint, rendererDraw )( JNIEnv*, jclass, jlong aRenderer, jint aWidth, jint aHeight, jdouble aCenterX,
                              jdouble aCenterY, jdouble aZoom, jdouble aDensity )
{
    if( auto* r = ptr<BoardRenderer>( aRenderer ) )
        return r->draw( { aWidth, aHeight, aCenterX, aCenterY, aZoom, aDensity } );

    return 0;
}


/** Last failed GPU upload sizes as 2 ints [vertexMB, indexMB]. */
JNI_FN( jintArray, rendererErrorSizesMB )( JNIEnv* aEnv, jclass, jlong aRenderer )
{
    int32_t sizes[2] = { 0, 0 };

    if( auto* r = ptr<BoardRenderer>( aRenderer ) )
        r->lastUploadSizesMB( sizes[0], sizes[1] );

    return toJIntArray( aEnv, sizes, 2 );
}
