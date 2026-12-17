/*
 * Netloom - PCB design for Android
 * Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
 *
 * JNI bindings for the board in 3D: the scene, its camera and its renderer. A camera is a
 * DoubleArray of 6: target x, y, z (mm), yaw, pitch (degrees), distance (mm).
 */
#include "jni_util.h"
#include "scene_renderer.h"

#include <string>
#include <vector>

using namespace jni;

namespace
{

using ScenePtr = std::shared_ptr<const kp_scene3d>;

constexpr jsize CAMERA_SIZE = 6;


const kp_scene3d* scenePtr( jlong aHandle )
{
    ScenePtr* box = ptr<ScenePtr>( aHandle );
    return box ? box->get() : nullptr;
}


bool readCamera( JNIEnv* aEnv, jdoubleArray aArray, kp_camera3d& aOut )
{
    if( !aArray || aEnv->GetArrayLength( aArray ) < CAMERA_SIZE )
        return false;

    jdouble v[CAMERA_SIZE];
    aEnv->GetDoubleArrayRegion( aArray, 0, CAMERA_SIZE, v );
    aOut = { { v[0], v[1], v[2] }, v[3], v[4], v[5] };
    return true;
}


void writeCamera( JNIEnv* aEnv, jdoubleArray aArray, const kp_camera3d& aCamera )
{
    const jdouble v[CAMERA_SIZE] = { aCamera.target[0], aCamera.target[1], aCamera.target[2],
                                     aCamera.yaw, aCamera.pitch, aCamera.distance };
    aEnv->SetDoubleArrayRegion( aArray, 0, CAMERA_SIZE, v );
}

} // namespace


/** The scene of a board; aPack = library pack of models, 0 = parts are boxes. 0 when there is nothing to show. */
JNI_FN( jlong, sceneBuild )( JNIEnv*, jclass, jlong aBoard, jlong aPack )
{
    const BoardPtr board = boardShared( aBoard );
    kp_scene3d*    scene = kp_scene3d_build( board.get(), libpackPtr( aPack ) );
    return scene ? handle( new ScenePtr( scene, kp_scene3d_free ) ) : 0;
}


JNI_FN( void, sceneFree )( JNIEnv*, jclass, jlong aScene )
{
    delete ptr<ScenePtr>( aScene );
}


/** 2 numbers: parts that ask for a 3D model, 1 when the board edge is closed. */
JNI_FN( jintArray, sceneInfo )( JNIEnv* aEnv, jclass, jlong aScene )
{
    const kp_scene3d* scene = scenePtr( aScene );
    return toJIntArray( aEnv, { kp_scene3d_part_count( scene ), kp_scene3d_outline_closed( scene ) } );
}


/** References of the parts that are shown as a box because their model is not there. */
JNI_FN( jobjectArray, sceneMissing )( JNIEnv* aEnv, jclass, jlong aScene )
{
    const kp_scene3d*        scene = scenePtr( aScene );
    std::vector<std::string> names;

    for( int32_t i = 0; i < kp_scene3d_missing_count( scene ); i++ )
        names.emplace_back( kp_scene3d_missing_reference( scene, i ) );

    return toJStringArray( aEnv, names );
}


JNI_FN( void, cameraFit )( JNIEnv* aEnv, jclass, jdoubleArray aCamera, jlong aScene, jdouble aAspect )
{
    kp_camera3d camera;

    if( readCamera( aEnv, aCamera, camera ) )
    {
        kp_camera3d_fit( &camera, scenePtr( aScene ), aAspect );
        writeCamera( aEnv, aCamera, camera );
    }
}


JNI_FN( void, cameraOrbit )( JNIEnv* aEnv, jclass, jdoubleArray aCamera, jdouble aDx, jdouble aDy )
{
    kp_camera3d camera;

    if( readCamera( aEnv, aCamera, camera ) )
    {
        kp_camera3d_orbit( &camera, aDx, aDy );
        writeCamera( aEnv, aCamera, camera );
    }
}


JNI_FN( void, cameraPan )( JNIEnv* aEnv, jclass, jdoubleArray aCamera, jdouble aDx, jdouble aDy )
{
    kp_camera3d camera;

    if( readCamera( aEnv, aCamera, camera ) )
    {
        kp_camera3d_pan( &camera, aDx, aDy );
        writeCamera( aEnv, aCamera, camera );
    }
}


JNI_FN( void, cameraZoom )( JNIEnv* aEnv, jclass, jdoubleArray aCamera, jlong aScene, jdouble aFactor, jdouble aX, jdouble aY )
{
    kp_camera3d camera;

    if( readCamera( aEnv, aCamera, camera ) )
    {
        kp_camera3d_zoom( &camera, scenePtr( aScene ), aFactor, aX, aY );
        writeCamera( aEnv, aCamera, camera );
    }
}


JNI_FN( jlong, sceneRendererCreate )( JNIEnv*, jclass )
{
    return handle( new SceneRenderer() );
}


JNI_FN( void, sceneRendererFree )( JNIEnv*, jclass, jlong aRenderer )
{
    delete ptr<SceneRenderer>( aRenderer );
}


JNI_FN( void, sceneRendererSetScene )( JNIEnv*, jclass, jlong aRenderer, jlong aScene )
{
    if( auto* r = ptr<SceneRenderer>( aRenderer ) )
    {
        ScenePtr* box = ptr<ScenePtr>( aScene );
        r->setScene( box ? *box : ScenePtr{} );
    }
}


JNI_FN( void, sceneRendererSurfaceCreated )( JNIEnv*, jclass, jlong aRenderer )
{
    if( auto* r = ptr<SceneRenderer>( aRenderer ) )
        r->surfaceCreated();
}


/** False once when the graphics memory was not enough. */
JNI_FN( jboolean, sceneRendererDraw )( JNIEnv* aEnv, jclass, jlong aRenderer, jint aWidth, jint aHeight, jdoubleArray aCamera )
{
    auto*       r = ptr<SceneRenderer>( aRenderer );
    kp_camera3d camera;

    if( !r || !readCamera( aEnv, aCamera, camera ) )
        return JNI_TRUE;

    return r->draw( aWidth, aHeight, camera ) ? JNI_TRUE : JNI_FALSE;
}
