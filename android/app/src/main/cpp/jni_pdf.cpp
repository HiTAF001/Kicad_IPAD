/*
 * Netloom - PCB design for Android
 * Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
 *
 * JNI bindings for the PDF output (kp_sch_pdf, kp_board_pdf).
 */
#include "jni_util.h"

#include <string>
#include <vector>

using namespace jni;


/** aFlags: color, frame, holes (KP_PDF_HOLES_*), negative. Schematics: aSheet (-1 = all); boards: aPages. */
JNI_FN( jlong, pdfMake )( JNIEnv* aEnv, jclass, jlong aBoard, jstring aBaseName, jint aSheet, jstring aPages,
                          jintArray aFlags, jdouble aScale, jstring aPaper, jstring aDate )
{
    const kp_board* b = boardPtr( aBoard );

    if( !b || !aFlags || aEnv->GetArrayLength( aFlags ) < 4 )
        return 0;

    jint flags[4] = {};
    aEnv->GetIntArrayRegion( aFlags, 0, 4, flags );

    const std::string base = fromJString( aEnv, aBaseName );
    const std::string pages = aPages ? fromJString( aEnv, aPages ) : std::string();
    const std::string paper = fromJString( aEnv, aPaper );
    const std::string date = fromJString( aEnv, aDate );

    kp_pdf_options options = {};
    options.color = flags[0];
    options.frame = flags[1];
    options.holes = flags[2];
    options.negative = flags[3];
    options.scale = aScale;
    options.paper = paper.c_str();
    options.date = date.c_str();

    char    error[1024] = {};
    kp_pdf* pdf = aPages ? kp_board_pdf( b, base.c_str(), pages.c_str(), &options, error, sizeof( error ) )
                         : kp_sch_pdf( b, aSheet, &options, error, sizeof( error ) );

    if( !pdf )
        throwNetloom( aEnv, error );

    return handle( pdf );
}


JNI_FN( void, pdfFree )( JNIEnv*, jclass, jlong aPdf )
{
    if( auto* pdf = ptr<kp_pdf>( aPdf ) )
        kp_pdf_free( pdf );
}


JNI_FN( jbyteArray, pdfData )( JNIEnv* aEnv, jclass, jlong aPdf )
{
    const kp_pdf* pdf = ptr<kp_pdf>( aPdf );
    size_t        length = 0;
    const char*   data = pdf ? kp_pdf_data( pdf, &length ) : nullptr;
    return toJByteArray( aEnv, data, data ? length : 0 );
}


/** Remarks for the user, e.g. that a larger page was needed. */
JNI_FN( jobjectArray, pdfNotes )( JNIEnv* aEnv, jclass, jlong aPdf )
{
    const kp_pdf*            pdf = ptr<kp_pdf>( aPdf );
    std::vector<std::string> out;

    for( int32_t i = 0; pdf && i < kp_pdf_note_count( pdf ); i++ )
        out.emplace_back( kp_pdf_note( pdf, i ) );

    return toJStringArray( aEnv, out );
}
