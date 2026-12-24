/*
 * Netloom - PCB design for Android
 * Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
 *
 * JNI bindings for length tuning (kp_tuner_*).
 */
#include "jni_util.h"

#include <vector>

using namespace jni;


/** Throws the reason when the item cannot be tuned. */
JNI_FN( jlong, tunerCreate )( JNIEnv* aEnv, jclass, jlong aBoard, jint aType, jint aIndex, jint aMode,
                              jbyteArray aProject, jbyteArray aDesignRules )
{
    ByteView  project( aEnv, aProject );
    ByteView  rules( aEnv, aDesignRules );
    char      error[512] = "";
    kp_tuner* t = kp_tuner_create( boardPtr( aBoard ), aType, aIndex, aMode, project.data(), project.size(),
                                   rules.data(), rules.size(), error, sizeof( error ) );

    if( !t )
        throwNetloom( aEnv, error[0] ? error : "The edit could not be made." );

    return handle( t );
}


JNI_FN( void, tunerFree )( JNIEnv*, jclass, jlong aTuner )
{
    if( auto* t = ptr<kp_tuner>( aTuner ) )
        kp_tuner_free( t );
}


/** Target, lowest and highest bump, spacing, corner percent, side. */
JNI_FN( jdoubleArray, tunerDefaults )( JNIEnv* aEnv, jclass, jlong aTuner )
{
    kp_tune_options o = {};
    kp_tuner_defaults( ptr<kp_tuner>( aTuner ), &o );
    return toJDoubleArray( aEnv, { o.target, o.min_amplitude, o.max_amplitude, o.spacing, (double) o.corner_percent,
                                   (double) o.side } );
}


/** Options as in tunerDefaults, null = the plain line without the pattern. Returns ok, reached, net, has pattern,
 *  bumps, length now, length without the pattern, new length, track width, mode, other net of the pair, its length
 *  now, its new length. */
JNI_FN( jdoubleArray, tunerPlan )( JNIEnv* aEnv, jclass, jlong aTuner, jdoubleArray aOptions )
{
    kp_tuner*                 t = ptr<kp_tuner>( aTuner );
    kp_tune_info              info = {};
    const std::vector<double> v = aOptions ? fromJDoubleArray( aEnv, aOptions ) : std::vector<double>();

    if( v.size() >= 6 )
    {
        const kp_tune_options o = { v[0], v[1], v[2], v[3], (int32_t) v[4], (int32_t) v[5] };
        kp_tuner_plan( t, &o, &info );
    }
    else
    {
        kp_tuner_straighten( t, &info );
    }

    return toJDoubleArray( aEnv, { (double) info.ok, (double) info.reached, (double) info.net,
                                   (double) info.has_pattern, (double) info.bumps, info.length_now,
                                   info.length_straight, info.length_new, kp_tuner_width( t ), (double) info.mode,
                                   (double) info.partner, info.partner_now, info.partner_new } );
}


JNI_FN( jstring, tunerMessage )( JNIEnv* aEnv, jclass, jlong aTuner )
{
    return toJString( aEnv, kp_tuner_message( ptr<kp_tuner>( aTuner ) ) );
}


/** x, y per point of the planned line, or of the plain line it replaces; aSecond: of a pair's other track. */
JNI_FN( jfloatArray, tunerPoints )( JNIEnv* aEnv, jclass, jlong aTuner, jboolean aPlain, jboolean aSecond )
{
    const kp_tuner* t = ptr<kp_tuner>( aTuner );
    size_t          count = 0;
    const float*    xy = aPlain ? kp_tuner_line( t, aSecond, &count ) : kp_tuner_path( t, aSecond, &count );
    return toJFloatArray( aEnv, xy, count );
}


JNI_FN( void, editApplyTune )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jlong aTuner )
{
    kp_doc*         doc = ptr<kp_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );
    const kp_tuner* t = ptr<kp_tuner>( aTuner );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b && t ? kp_edit_apply_tune( doc, b, t, aErr, aSize ) : 0; } );
}


JNI_FN( jdouble, netLength )( JNIEnv*, jclass, jlong aBoard, jint aNet )
{
    return kp_board_net_length( boardPtr( aBoard ), aNet, nullptr );
}
