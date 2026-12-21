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


/// Inverse of a column-major 4x4 matrix; false when it has none.
bool invert4( const float* aM, double* aOut )
{
    double m[16];

    for( int i = 0; i < 16; i++ )
        m[i] = aM[i];

    double inv[16];
    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14]
             + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14]
             - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13]
             + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13]
              - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14]
             - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14]
             + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13]
             - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13]
              + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14]
             + m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14]
             - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13]
              + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13]
              - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10]
             - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10]
             + m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9]
              - m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9]
              + m[8] * m[1] * m[6] - m[8] * m[2] * m[5];

    const double det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];

    if( det == 0.0 )
        return false;

    for( int i = 0; i < 16; i++ )
        aOut[i] = inv[i] / det;

    return true;
}


/// A clip-space point (x, y, z) back to the world frame.
void unproject( const double* aInv, double aX, double aY, double aZ, double* aOut )
{
    double w = 0.0;

    for( int r = 0; r < 4; r++ )
    {
        const double v = aInv[r] * aX + aInv[4 + r] * aY + aInv[8 + r] * aZ + aInv[12 + r];

        if( r < 3 )
            aOut[r] = v;
        else
            w = v;
    }

    for( int r = 0; r < 3; r++ )
        aOut[r] = w != 0.0 ? aOut[r] / w : aOut[r];
}


void writeCamera( JNIEnv* aEnv, jdoubleArray aArray, const kp_camera3d& aCamera )
{
    const jdouble v[CAMERA_SIZE] = { aCamera.target[0], aCamera.target[1], aCamera.target[2],
                                     aCamera.yaw, aCamera.pitch, aCamera.distance };
    aEnv->SetDoubleArrayRegion( aArray, 0, CAMERA_SIZE, v );
}

} // namespace


JNI_FN( jlong, partModelsCreate )( JNIEnv*, jclass )
{
    return handle( kp_part_models_create() );
}


JNI_FN( void, partModelsFree )( JNIEnv*, jclass, jlong aModels )
{
    kp_part_models_free( ptr<kp_part_models>( aModels ) );
}


JNI_FN( jint, partModelsUpdate )( JNIEnv*, jclass, jlong aModels, jlong aBoard, jlong aPack )
{
    const BoardPtr board = boardShared( aBoard );
    return kp_part_models_update( ptr<kp_part_models>( aModels ), board.get(), libpackPtr( aPack ) );
}


JNI_FN( jboolean, partModelsWants )( JNIEnv* aEnv, jclass, jlong aModels, jstring aFileName )
{
    return kp_part_models_wants( ptr<kp_part_models>( aModels ), fromJString( aEnv, aFileName ).c_str() ) != 0;
}


JNI_FN( jboolean, partModelsAdd )( JNIEnv* aEnv, jclass, jlong aModels, jstring aFileName, jbyteArray aData )
{
    const ByteView data( aEnv, aData );
    return kp_part_models_add( ptr<kp_part_models>( aModels ), fromJString( aEnv, aFileName ).c_str(), data.data(),
                               data.size() ) != 0;
}


JNI_FN( void, partModelsSearchDone )( JNIEnv*, jclass, jlong aModels )
{
    kp_part_models_search_done( ptr<kp_part_models>( aModels ) );
}


/** The scene of a board; aPack = library pack of models, 0 = parts are boxes; aOwn = models from elsewhere or 0.
 *  0 when there is nothing to show. */
JNI_FN( jlong, sceneBuild )( JNIEnv*, jclass, jlong aBoard, jlong aPack, jlong aOwn )
{
    const BoardPtr board = boardShared( aBoard );
    kp_scene3d*    scene = kp_scene3d_build( board.get(), libpackPtr( aPack ), ptr<kp_part_models>( aOwn ) );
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


/** The footprint whose 3D part is under a view point (nx, ny from -1 to 1, y up), -1 if none. */
JNI_FN( jint, scenePick )( JNIEnv* aEnv, jclass, jlong aScene, jdoubleArray aCamera, jdouble aAspect, jdouble aNx,
                           jdouble aNy )
{
    const kp_scene3d* scene = scenePtr( aScene );
    kp_camera3d       camera;

    if( !scene || !readCamera( aEnv, aCamera, camera ) )
        return -1;

    const kp_frame3d frame = kp_camera3d_frame( &camera, scene, aAspect, 0 );
    double           inv[16];

    if( !invert4( frame.view_projection, inv ) )
        return -1;

    double nearPt[3], farPt[3];
    unproject( inv, aNx, aNy, -1.0, nearPt );
    unproject( inv, aNx, aNy, 1.0, farPt );
    return kp_scene3d_pick( scene, nearPt[0], nearPt[1], nearPt[2], farPt[0] - nearPt[0], farPt[1] - nearPt[1],
                            farPt[2] - nearPt[2] );
}


/** The board footprints whose parts are drawn highlighted. */
JNI_FN( void, sceneRendererSetSelected )( JNIEnv* aEnv, jclass, jlong aRenderer, jintArray aFootprints )
{
    if( auto* r = ptr<SceneRenderer>( aRenderer ) )
        r->setSelected( aFootprints ? fromJIntArray( aEnv, aFootprints ) : std::vector<int32_t>() );
}
