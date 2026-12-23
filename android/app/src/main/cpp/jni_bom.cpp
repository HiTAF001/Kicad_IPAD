/*
 * Netloom - PCB design for Android
 * Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
 *
 * JNI bindings for the bill of materials (kp_sch_bom).
 */
#include "jni_util.h"

#include <string>
#include <vector>

using namespace jni;


/** 0 when the board is no schematic. */
JNI_FN( jlong, bomMake )( JNIEnv*, jclass, jlong aBoard, jboolean aGroup, jboolean aWithoutDnp )
{
    return handle( kp_sch_bom( boardPtr( aBoard ), aGroup ? 1 : 0, aWithoutDnp ? 1 : 0, 1 ) );
}


JNI_FN( void, bomFree )( JNIEnv*, jclass, jlong aBom )
{
    if( auto* bom = ptr<kp_bom>( aBom ) )
        kp_bom_free( bom );
}


/** Parts, parts without a number, lines. */
JNI_FN( jintArray, bomCounts )( JNIEnv* aEnv, jclass, jlong aBom )
{
    const kp_bom* bom = ptr<kp_bom>( aBom );
    return toJIntArray( aEnv, { kp_bom_part_count( bom ), kp_bom_unannotated_count( bom ), kp_bom_line_count( bom ) } );
}


JNI_FN( jobjectArray, bomFieldNames )( JNIEnv* aEnv, jclass, jlong aBom )
{
    const kp_bom*            bom = ptr<kp_bom>( aBom );
    std::vector<std::string> out;

    for( int32_t i = 0; i < kp_bom_field_count( bom ); i++ )
        out.emplace_back( kp_bom_field_name( bom, i ) );

    return toJStringArray( aEnv, out );
}


/** References as shown, value, footprint, then the user's fields. */
JNI_FN( jobjectArray, bomLineTexts )( JNIEnv* aEnv, jclass, jlong aBom, jint aLine )
{
    const kp_bom*            bom = ptr<kp_bom>( aBom );
    std::vector<std::string> out = { kp_bom_line_references( bom, aLine ), kp_bom_line_value( bom, aLine ),
                                     kp_bom_line_footprint( bom, aLine ) };

    for( int32_t i = 0; i < kp_bom_field_count( bom ); i++ )
        out.emplace_back( kp_bom_line_field( bom, aLine, i ) );

    return toJStringArray( aEnv, out );
}


/** The reference of every part of a line. */
JNI_FN( jobjectArray, bomLineReferences )( JNIEnv* aEnv, jclass, jlong aBom, jint aLine )
{
    const kp_bom*            bom = ptr<kp_bom>( aBom );
    std::vector<std::string> out;

    for( int32_t i = 0; i < kp_bom_line_quantity( bom, aLine ); i++ )
        out.emplace_back( kp_bom_line_part( bom, aLine, i, nullptr, nullptr ) );

    return toJStringArray( aEnv, out );
}


/** Sheet and symbol of every part of a line. */
JNI_FN( jintArray, bomLinePlaces )( JNIEnv* aEnv, jclass, jlong aBom, jint aLine )
{
    const kp_bom*        bom = ptr<kp_bom>( aBom );
    std::vector<int32_t> out;

    for( int32_t i = 0; i < kp_bom_line_quantity( bom, aLine ); i++ )
    {
        int32_t sheet = 0, symbol = 0;
        kp_bom_line_part( bom, aLine, i, &sheet, &symbol );
        out.push_back( sheet );
        out.push_back( symbol );
    }

    return toJIntArray( aEnv, out );
}


JNI_FN( jboolean, bomLineNotFitted )( JNIEnv*, jclass, jlong aBom, jint aLine )
{
    return kp_bom_line_dnp( ptr<kp_bom>( aBom ), aLine ) ? JNI_TRUE : JNI_FALSE;
}


JNI_FN( jbyteArray, bomCsv )( JNIEnv* aEnv, jclass, jlong aBom )
{
    size_t      length = 0;
    const char* data = kp_bom_csv( ptr<kp_bom>( aBom ), &length );
    return toJByteArray( aEnv, data, length );
}
