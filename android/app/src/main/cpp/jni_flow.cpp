/*
 * Netloom - PCB design for Android
 * Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
 *
 * JNI bindings for the voltage drop in the copper of a net (kp_flow_*) and its map over the board.
 */
#include "board_renderer.h"
#include "jni_util.h"

#include <string>
#include <vector>

using namespace jni;


JNI_FN( jstring, flowNetsJson )( JNIEnv* aEnv, jclass, jlong aBoard )
{
    return toJString( aEnv, kp_flow_nets_json( boardPtr( aBoard ) ) );
}


JNI_FN( jstring, flowPadsJson )( JNIEnv* aEnv, jclass, jlong aBoard, jint aNet )
{
    return toJString( aEnv, kp_flow_pads_json( boardPtr( aBoard ), aNet ) );
}


JNI_FN( jlong, flowCreate )( JNIEnv*, jclass )
{
    return handle( kp_flow_create() );
}


JNI_FN( void, flowFree )( JNIEnv*, jclass, jlong aFlow )
{
    kp_flow_free( ptr<kp_flow>( aFlow ) );
}


JNI_FN( void, flowStop )( JNIEnv*, jclass, jlong aFlow )
{
    kp_flow_stop( ptr<kp_flow>( aFlow ) );
}


/** The result as text; throws the reason, which is empty after flowStop. */
JNI_FN( jstring, flowSolve )( JNIEnv* aEnv, jclass, jlong aFlow, jlong aBoard, jint aNet, jintArray aSources, jintArray aLoads,
                              jdoubleArray aAmps, jdouble aCelsius )
{
    const std::vector<int32_t> sources = fromJIntArray( aEnv, aSources );
    const std::vector<int32_t> loads = fromJIntArray( aEnv, aLoads );
    const std::vector<double>  amps = fromJDoubleArray( aEnv, aAmps );
    char                       error[256] = "";
    kp_flow*                   flow = ptr<kp_flow>( aFlow );

    if( amps.size() != loads.size()
        || !kp_flow_solve( flow, boardPtr( aBoard ), aNet, sources.data(), (int32_t) sources.size(), loads.data(), amps.data(),
                           (int32_t) loads.size(), aCelsius, error, sizeof( error ) ) )
    {
        throwNetloom( aEnv, error );
        return nullptr;
    }

    return toJString( aEnv, kp_flow_result_json( flow ) );
}


/** Points of all steps after each other; aCounts (KP_FLOW_STEPS long) gets how many each has. */
JNI_FN( jfloatArray, flowMap )( JNIEnv* aEnv, jclass, jlong aFlow, jint aLayer, jint aWhat, jintArray aCounts )
{
    std::vector<float> all;
    jint               counts[KP_FLOW_STEPS] = {};

    for( int step = 0; step < KP_FLOW_STEPS; ++step )
    {
        int32_t      count = 0;
        const float* xy = kp_flow_map( ptr<kp_flow>( aFlow ), aLayer, aWhat, step, &count );

        if( xy && count > 0 )
            all.insert( all.end(), xy, xy + 2 * static_cast<size_t>( count ) );

        counts[step] = count;
    }

    aEnv->SetIntArrayRegion( aCounts, 0, KP_FLOW_STEPS, counts );
    return toJFloatArray( aEnv, all );
}


/** Red, green, blue of every step. */
JNI_FN( jfloatArray, flowColors )( JNIEnv* aEnv, jclass )
{
    std::vector<float> all( 3 * KP_FLOW_STEPS );

    for( int step = 0; step < KP_FLOW_STEPS; ++step )
        kp_flow_color( step, all.data() + 3 * step );

    return toJFloatArray( aEnv, all );
}


/** What flowMap gave, to be drawn over the board; null points = none. */
JNI_FN( void, rendererSetMap )( JNIEnv* aEnv, jclass, jlong aRenderer, jfloatArray aPoints, jintArray aCounts )
{
    BoardRenderer* r = ptr<BoardRenderer>( aRenderer );

    if( !r )
        return;

    std::shared_ptr<MapData> map;

    if( aPoints && aCounts )
    {
        map = std::make_shared<MapData>();
        map->points = fromJFloatArray( aEnv, aPoints );
        const std::vector<int32_t> counts = fromJIntArray( aEnv, aCounts );
        size_t                     points = 0;

        for( size_t step = 0; step < counts.size(); ++step )
        {
            MapData::Step s;
            s.count = counts[step];
            kp_flow_color( static_cast<int32_t>( step ), s.color );
            points += static_cast<size_t>( s.count );
            map->steps.push_back( s );
        }

        if( 2 * points != map->points.size() )
            map.reset();
    }

    r->setMap( map );
}
