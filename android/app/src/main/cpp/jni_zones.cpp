/*
 * Netloom - PCB design for Android
 * Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
 *
 * JNI bindings for copper zone filling (kp_zone_fill_*) and zone settings / creation / editing
 * (kp_board_zone_settings, kp_edit_zone_fills, kp_edit_add_zone, kp_edit_set_zone,
 * kp_edit_set_zone_outline).
 */
#include "jni_util.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

using namespace jni;

namespace
{

/** Unpacks Kotlin primitive arrays and name into a kp_zone_settings struct. */
bool readZoneSettings( JNIEnv* aEnv, jintArray aInts, jdoubleArray aDoubles, jintArray aLayers, jstring aName,
                       kp_zone_settings& aOut )
{
    const std::vector<int32_t> ints = fromJIntArray( aEnv, aInts );
    const std::vector<double>  doubles = fromJDoubleArray( aEnv, aDoubles );
    const std::vector<int32_t> layers = fromJIntArray( aEnv, aLayers );

    if( ints.size() < 6 || doubles.size() < 9 )
        return false;

    aOut = kp_zone_settings {};
    aOut.net = ints[0];
    aOut.priority = ints[1];
    aOut.pad_connection = ints[2];
    aOut.islands = ints[3];
    aOut.hatch = ints[4] != 0 ? 1 : 0;
    aOut.smoothing = ints[5];

    aOut.clearance = doubles[0];
    aOut.min_thickness = doubles[1];
    aOut.thermal_gap = doubles[2];
    aOut.thermal_width = doubles[3];
    aOut.island_area_min = doubles[4];
    aOut.hatch_thickness = doubles[5];
    aOut.hatch_gap = doubles[6];
    aOut.hatch_angle = doubles[7];
    aOut.smoothing_radius = doubles[8];

    const size_t layerCount = std::min( layers.size(), static_cast<size_t>( 32 ) );
    aOut.layer_count = static_cast<int32_t>( layerCount );

    for( size_t i = 0; i < layerCount; i++ )
        aOut.layers[i] = layers[i];

    const std::string name = fromJString( aEnv, aName );
    size_t            nameLen = std::min( name.size(), sizeof( aOut.name ) - 1 );

    if( nameLen < name.size() )
    {
        // Do not split a multi-byte UTF-8 sequence when truncating to name[128].
        while( nameLen > 0 && ( static_cast<unsigned char>( name[nameLen] ) & 0xC0 ) == 0x80 )
            nameLen--;
    }

    if( nameLen > 0 )
        std::memcpy( aOut.name, name.data(), nameLen );

    aOut.name[nameLen] = '\0';
    return true;
}

} // namespace


// ---- Copper zone filling (kp_zone_fill_*) ------------------------------------------------

JNI_FN( jlong, zoneFillCreate )( JNIEnv*, jclass )
{
    return handle( kp_zone_fill_create() );
}


JNI_FN( void, zoneFillFree )( JNIEnv*, jclass, jlong aFill )
{
    if( auto* f = ptr<kp_zone_fill>( aFill ) )
        kp_zone_fill_free( f );
}


JNI_FN( jboolean, zoneFillRun )( JNIEnv* aEnv, jclass, jlong aFill, jlong aBoard, jbyteArray aProjectJson,
                                 jbyteArray aRules, jint aThreads )
{
    kp_zone_fill* f = ptr<kp_zone_fill>( aFill );
    BoardPtr      board = boardShared( aBoard );

    if( !f || !board )
        return JNI_FALSE;

    ByteView      pro( aEnv, aProjectJson );
    ByteView      dru( aEnv, aRules );
    const int32_t ok = kp_zone_fill_run( f, board.get(), pro.size() > 0 ? pro.data() : nullptr, pro.size(),
                                         dru.size() > 0 ? dru.data() : nullptr, dru.size(), aThreads );
    return ok != 0 ? JNI_TRUE : JNI_FALSE;
}


JNI_FN( void, zoneFillCancel )( JNIEnv*, jclass, jlong aFill )
{
    if( auto* f = ptr<kp_zone_fill>( aFill ) )
        kp_zone_fill_cancel( f );
}


JNI_FN( jdouble, zoneFillProgress )( JNIEnv*, jclass, jlong aFill )
{
    const kp_zone_fill* f = ptr<kp_zone_fill>( aFill );
    return f ? kp_zone_fill_progress( f ) : 0.0;
}


JNI_FN( jint, zoneFillZones )( JNIEnv*, jclass, jlong aFill )
{
    const kp_zone_fill* f = ptr<kp_zone_fill>( aFill );
    return f ? kp_zone_fill_zones( f ) : 0;
}


JNI_FN( jint, zoneFillRemovedIslands )( JNIEnv*, jclass, jlong aFill )
{
    const kp_zone_fill* f = ptr<kp_zone_fill>( aFill );
    return f ? kp_zone_fill_removed_islands( f ) : 0;
}


JNI_FN( jdouble, zoneFillMs )( JNIEnv*, jclass, jlong aFill )
{
    const kp_zone_fill* f = ptr<kp_zone_fill>( aFill );
    return f ? kp_zone_fill_ms( f ) : 0.0;
}


JNI_FN( jstring, zoneFillNote )( JNIEnv* aEnv, jclass, jlong aFill )
{
    const kp_zone_fill* f = ptr<kp_zone_fill>( aFill );
    return toJString( aEnv, f ? kp_zone_fill_note( f ) : "" );
}


JNI_FN( void, editZoneFills )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jlong aFill )
{
    kp_doc*             doc = ptr<kp_doc>( aDoc );
    const kp_board*     b = boardPtr( aBoard );
    const kp_zone_fill* f = ptr<kp_zone_fill>( aFill );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b && f ? kp_edit_zone_fills( doc, b, f, aErr, aSize ) : 0; } );
}


// ---- Zone settings and edits -------------------------------------------------------------

/**
 * Numeric fields of kp_zone_settings, or null if the zone index is invalid:
 * 0 net, 1 priority, 2 clearance, 3 min_thickness, 4 pad_connection, 5 thermal_gap,
 * 6 thermal_width, 7 islands, 8 island_area_min, 9 hatch (0/1), 10 hatch_thickness,
 * 11 hatch_gap, 12 hatch_angle, 13 smoothing, 14 smoothing_radius, 15 layer_count,
 * 16..16+layer_count-1 layers[].
 */
JNI_FN( jdoubleArray, zoneSettingsNumbers )( JNIEnv* aEnv, jclass, jlong aBoard, jint aZone )
{
    const kp_board*  b = boardPtr( aBoard );
    kp_zone_settings s = {};

    if( !b || kp_board_zone_settings( b, aZone, &s ) == 0 )
        return nullptr;

    const int32_t       layerCount = std::clamp( s.layer_count, 0, 32 );
    std::vector<double> out;
    out.reserve( 16 + static_cast<size_t>( layerCount ) );
    out.push_back( static_cast<double>( s.net ) );
    out.push_back( static_cast<double>( s.priority ) );
    out.push_back( s.clearance );
    out.push_back( s.min_thickness );
    out.push_back( static_cast<double>( s.pad_connection ) );
    out.push_back( s.thermal_gap );
    out.push_back( s.thermal_width );
    out.push_back( static_cast<double>( s.islands ) );
    out.push_back( s.island_area_min );
    out.push_back( s.hatch != 0 ? 1.0 : 0.0 );
    out.push_back( s.hatch_thickness );
    out.push_back( s.hatch_gap );
    out.push_back( s.hatch_angle );
    out.push_back( static_cast<double>( s.smoothing ) );
    out.push_back( s.smoothing_radius );
    out.push_back( static_cast<double>( layerCount ) );

    for( int32_t i = 0; i < layerCount; i++ )
        out.push_back( static_cast<double>( s.layers[i] ) );

    return toJDoubleArray( aEnv, out );
}


JNI_FN( jstring, zoneSettingsName )( JNIEnv* aEnv, jclass, jlong aBoard, jint aZone )
{
    const kp_board*  b = boardPtr( aBoard );
    kp_zone_settings s = {};

    if( !b || kp_board_zone_settings( b, aZone, &s ) == 0 )
        return toJString( aEnv, "" );

    return toJString( aEnv, s.name );
}


JNI_FN( void, editAddZone )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jdoubleArray aXy, jintArray aInts,
                             jdoubleArray aDoubles, jintArray aLayers, jstring aName )
{
    kp_doc*                   doc = ptr<kp_doc>( aDoc );
    const kp_board*           b = boardPtr( aBoard );
    const std::vector<double> xy = fromJDoubleArray( aEnv, aXy );
    const int32_t             points = static_cast<int32_t>( xy.size() / 2 );
    kp_zone_settings          s = {};
    const bool                hasSettings = readZoneSettings( aEnv, aInts, aDoubles, aLayers, aName, s );

    edit( aEnv,
          [&]( char* aErr, size_t aSize )
          {
              return doc && b && hasSettings ? kp_edit_add_zone( doc, b, xy.data(), points, &s, aErr, aSize ) : 0;
          } );
}


JNI_FN( void, editSetZone )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jint aZone, jintArray aInts,
                             jdoubleArray aDoubles, jintArray aLayers, jstring aName )
{
    kp_doc*          doc = ptr<kp_doc>( aDoc );
    const kp_board*  b = boardPtr( aBoard );
    kp_zone_settings s = {};
    const bool       hasSettings = readZoneSettings( aEnv, aInts, aDoubles, aLayers, aName, s );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b && hasSettings ? kp_edit_set_zone( doc, b, aZone, &s, aErr, aSize ) : 0; } );
}


JNI_FN( void, editSetZoneOutline )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jint aZone, jdoubleArray aXy )
{
    kp_doc*                   doc = ptr<kp_doc>( aDoc );
    const kp_board*           b = boardPtr( aBoard );
    const std::vector<double> xy = fromJDoubleArray( aEnv, aXy );
    const int32_t             points = static_cast<int32_t>( xy.size() / 2 );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b ? kp_edit_set_zone_outline( doc, b, aZone, xy.data(), points, aErr, aSize ) : 0; } );
}
