/*
 * Netloom - PCB design for Android
 * Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
 *
 * JNI bindings for antennas made of the board's own copper (kp_antenna_*). JSON crosses as UTF-8 bytes.
 */
#include "jni_util.h"

#include <cstring>
#include <string>

using namespace jni;

namespace
{

jbyteArray bytesOf( JNIEnv* aEnv, const char* aText )
{
    return toJByteArray( aEnv, aText, aText ? std::strlen( aText ) : 0 );
}

}


JNI_FN( jlong, antennaCreate )( JNIEnv* aEnv, jclass, jint aKind, jdouble aMhz, jdouble aEr, jdouble aTanD, jdouble aHeight,
                                jdouble aCopper )
{
    kp_antenna* antenna = kp_antenna_create( aKind, aMhz, aEr, aTanD, aHeight, aCopper );

    if( !antenna )
        throwNetloom( aEnv, "The antenna could not be made." );

    return handle( antenna );
}


JNI_FN( void, antennaFree )( JNIEnv*, jclass, jlong aAntenna )
{
    if( auto* antenna = ptr<kp_antenna>( aAntenna ) )
        kp_antenna_free( antenna );
}


JNI_FN( jbyteArray, antennaFieldsJson )( JNIEnv* aEnv, jclass, jlong aAntenna )
{
    return bytesOf( aEnv, kp_antenna_fields_json( ptr<kp_antenna>( aAntenna ) ) );
}


JNI_FN( jbyteArray, antennaShapeJson )( JNIEnv* aEnv, jclass, jlong aAntenna )
{
    return bytesOf( aEnv, kp_antenna_shape_json( ptr<kp_antenna>( aAntenna ) ) );
}


JNI_FN( jbyteArray, antennaResultJson )( JNIEnv* aEnv, jclass, jlong aAntenna )
{
    return bytesOf( aEnv, kp_antenna_result_json( ptr<kp_antenna>( aAntenna ) ) );
}


JNI_FN( void, antennaSet )( JNIEnv* aEnv, jclass, jlong aAntenna, jstring aKey, jstring aValue )
{
    const std::string key = fromJString( aEnv, aKey );
    const std::string value = fromJString( aEnv, aValue );
    char              error[512] = "";

    if( !kp_antenna_set( ptr<kp_antenna>( aAntenna ), key.c_str(), value.c_str(), error, sizeof( error ) ) )
        throwNetloom( aEnv, error );
}


JNI_FN( void, antennaDesign )( JNIEnv*, jclass, jlong aAntenna )
{
    kp_antenna_design( ptr<kp_antenna>( aAntenna ) );
}


JNI_FN( jboolean, antennaRun )( JNIEnv* aEnv, jclass, jlong aAntenna, jboolean aTune, jint aThreads )
{
    char          error[512] = "";
    const int32_t done = kp_antenna_run( ptr<kp_antenna>( aAntenna ), aTune ? 1 : 0, 1.0, aThreads, error, sizeof( error ) );

    if( done < 0 )
        throwNetloom( aEnv, error );

    return done == 1;
}


JNI_FN( jdouble, antennaProgress )( JNIEnv*, jclass, jlong aAntenna )
{
    return kp_antenna_progress( ptr<kp_antenna>( aAntenna ) );
}


JNI_FN( void, antennaCancel )( JNIEnv*, jclass, jlong aAntenna )
{
    kp_antenna_cancel( ptr<kp_antenna>( aAntenna ) );
}


JNI_FN( jbyteArray, antennaFootprint )( JNIEnv* aEnv, jclass, jlong aAntenna )
{
    size_t      length = 0;
    const char* text = kp_antenna_footprint( ptr<kp_antenna>( aAntenna ), nullptr, &length );
    return toJByteArray( aEnv, text, length );
}
