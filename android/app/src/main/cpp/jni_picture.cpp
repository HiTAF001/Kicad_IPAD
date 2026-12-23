/*
 * Netloom - PCB design for Android
 * Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
 *
 * JNI bindings for a picture as a footprint (kp_picture_*).
 */
#include "jni_util.h"

#include <string>
#include <vector>

using namespace jni;

namespace
{

kp_picture_settings settingsOf( jint aThreshold, jboolean aInverted, jdouble aWidth, jdouble aSpeck )
{
    kp_picture_settings s;
    s.threshold = aThreshold;
    s.inverted = aInverted ? 1 : 0;
    s.width_mm = aWidth;
    s.speck_mm2 = aSpeck;
    return s;
}

}


JNI_FN( jlong, pictureCreate )( JNIEnv* aEnv, jclass, jbyteArray aRgba, jint aWidth, jint aHeight )
{
    if( !aRgba || aWidth < 1 || aHeight < 1 || aEnv->GetArrayLength( aRgba ) / 4 / aWidth < aHeight )
        return 0;

    jbyte*      bytes = aEnv->GetByteArrayElements( aRgba, nullptr );
    kp_picture* picture = bytes ? kp_picture_create_rgba( reinterpret_cast<const uint8_t*>( bytes ), aWidth, aHeight ) : nullptr;

    if( bytes )
        aEnv->ReleaseByteArrayElements( aRgba, bytes, JNI_ABORT );

    return handle( picture );
}


JNI_FN( void, pictureFree )( JNIEnv*, jclass, jlong aPicture )
{
    kp_picture_free( ptr<kp_picture>( aPicture ) );
}


JNI_FN( jint, pictureThreshold )( JNIEnv*, jclass, jlong aPicture )
{
    return kp_picture_threshold( ptr<kp_picture>( aPicture ) );
}


JNI_FN( jboolean, pictureLightOnDark )( JNIEnv*, jclass, jlong aPicture )
{
    return kp_picture_light_on_dark( ptr<kp_picture>( aPicture ) ) != 0;
}


/// Puts width, height, points and the share of thin lines into aInfo; returns the outlines as x, y, x, y ...
JNI_FN( jobjectArray, pictureTrace )( JNIEnv* aEnv, jclass, jlong aPicture, jint aThreshold, jboolean aInverted, jdouble aWidth,
                                      jdouble aSpeck, jdoubleArray aInfo )
{
    kp_picture*               picture = ptr<kp_picture>( aPicture );
    const kp_picture_settings s = settingsOf( aThreshold, aInverted, aWidth, aSpeck );
    kp_picture_info           info;
    char                      error[256] = "";

    if( !kp_picture_trace( picture, &s, &info, error, sizeof( error ) ) )
    {
        throwNetloom( aEnv, error );
        return nullptr;
    }

    const jdouble numbers[4] = { info.width_mm, info.height_mm, static_cast<jdouble>( info.points ), info.thin };
    aEnv->SetDoubleArrayRegion( aInfo, 0, 4, numbers );

    const int32_t count = kp_picture_line_count( picture );
    jclass        type = aEnv->FindClass( "[F" );
    jobjectArray  out = aEnv->NewObjectArray( count, type, nullptr );

    for( int32_t i = 0; out && i < count; ++i )
    {
        int32_t                  points = 0;
        const double*            line = kp_picture_line( picture, i, &points );
        const std::vector<float> flat( line, line + 2 * static_cast<size_t>( points ) );
        jfloatArray              one = aEnv->NewFloatArray( 2 * points );

        if( !one )
            return nullptr;

        aEnv->SetFloatArrayRegion( one, 0, 2 * points, flat.data() );
        aEnv->SetObjectArrayElement( out, i, one );
        aEnv->DeleteLocalRef( one );
    }

    return out;
}


JNI_FN( jbyteArray, pictureFootprint )( JNIEnv* aEnv, jclass, jlong aPicture, jint aThreshold, jboolean aInverted, jdouble aWidth,
                                        jdouble aSpeck, jstring aName, jstring aLayers )
{
    kp_picture*               picture = ptr<kp_picture>( aPicture );
    const kp_picture_settings s = settingsOf( aThreshold, aInverted, aWidth, aSpeck );
    kp_picture_info           info;
    char                      error[256] = "";

    if( !kp_picture_trace( picture, &s, &info, error, sizeof( error ) ) )
    {
        throwNetloom( aEnv, error );
        return nullptr;
    }

    size_t      length = 0;
    const char* text = kp_picture_footprint( picture, fromJString( aEnv, aName ).c_str(), fromJString( aEnv, aLayers ).c_str(),
                                             &length );
    return toJByteArray( aEnv, text, length );
}
