/*
 * Netloom - PCB design for Android
 * Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
 *
 * JNI bindings for the STEP output (kp_board_step).
 */
#include "jni_util.h"

#include <memory>
#include <string>
#include <vector>

using namespace jni;

namespace
{

/** What sceneBuild (jni_scene.cpp) hands out. */
using ScenePtr = std::shared_ptr<const kp_scene3d>;

}


/** aFlags: parts (KP_STEP_PARTS_*), origin (KP_STEP_ORIGIN_*), via holes. aScene 0 = no parts. */
JNI_FN( jlong, stepMake )( JNIEnv* aEnv, jclass, jlong aBoard, jlong aScene, jstring aBaseName, jintArray aFlags,
                           jstring aDate )
{
    const BoardPtr board = boardShared( aBoard );

    if( !board || !aFlags || aEnv->GetArrayLength( aFlags ) < 3 )
        return 0;

    jint flags[3] = {};
    aEnv->GetIntArrayRegion( aFlags, 0, 3, flags );

    const ScenePtr*   box = ptr<ScenePtr>( aScene );
    const ScenePtr    scene = box ? *box : ScenePtr{};
    const std::string base = fromJString( aEnv, aBaseName );
    const std::string date = fromJString( aEnv, aDate );

    kp_step_options options = {};
    options.parts = flags[0];
    options.origin = flags[1];
    options.via_holes = flags[2];
    options.date = date.c_str();

    char     error[1024] = {};
    kp_step* step = kp_board_step( board.get(), scene.get(), base.c_str(), &options, error, sizeof( error ) );

    if( !step )
        throwNetloom( aEnv, error );

    return handle( step );
}


JNI_FN( void, stepFree )( JNIEnv*, jclass, jlong aStep )
{
    if( auto* step = ptr<kp_step>( aStep ) )
        kp_step_free( step );
}


JNI_FN( jbyteArray, stepData )( JNIEnv* aEnv, jclass, jlong aStep )
{
    const kp_step* step = ptr<kp_step>( aStep );
    size_t         length = 0;
    const char*    data = step ? kp_step_data( step, &length ) : nullptr;
    return toJByteArray( aEnv, data, data ? length : 0 );
}


/** Remarks for the user, e.g. parts without a 3D model. */
JNI_FN( jobjectArray, stepNotes )( JNIEnv* aEnv, jclass, jlong aStep )
{
    const kp_step*           step = ptr<kp_step>( aStep );
    std::vector<std::string> out;

    for( int32_t i = 0; step && i < kp_step_note_count( step ); i++ )
        out.emplace_back( kp_step_note( step, i ) );

    return toJStringArray( aEnv, out );
}
