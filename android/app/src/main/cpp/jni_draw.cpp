/*
 * Netloom - PCB design for Android
 * Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
 *
 * JNI bindings for board texts and graphic shapes (kp_board_drawing_count, kp_doc_text_props,
 * kp_edit_add_text, kp_edit_set_text, kp_doc_shape_props, kp_edit_add_shape, kp_edit_set_shape).
 */
#include "jni_util.h"

#include <string>
#include <vector>

using namespace jni;

namespace
{

/** Unpacks Kotlin primitive arrays and text into a kp_text_props struct. */
bool readTextProps( JNIEnv* aEnv, jstring aText, jintArray aInts, jdoubleArray aDoubles, std::string& aTextStorage,
                    kp_text_props& aOut )
{
    const std::vector<int32_t> ints = fromJIntArray( aEnv, aInts );
    const std::vector<double>  doubles = fromJDoubleArray( aEnv, aDoubles );

    if( ints.size() < 8 || doubles.size() < 4 )
        return false;

    aTextStorage = fromJString( aEnv, aText );
    aOut = kp_text_props {};
    aOut.text = aTextStorage.c_str();
    aOut.layer = ints[0];
    aOut.h_align = ints[1];
    aOut.v_align = ints[2];
    aOut.bold = ints[3] != 0 ? 1 : 0;
    aOut.italic = ints[4] != 0 ? 1 : 0;
    aOut.mirrored = ints[5];
    aOut.knockout = ints[6] != 0 ? 1 : 0;
    aOut.visible = ints[7] != 0 ? 1 : 0;

    aOut.width = doubles[0];
    aOut.height = doubles[1];
    aOut.thickness = doubles[2];
    aOut.angle = doubles[3];
    return true;
}

} // namespace


JNI_FN( jint, boardDrawingCount )( JNIEnv*, jclass, jlong aBoard, jint aType )
{
    const kp_board* b = boardPtr( aBoard );
    return b ? kp_board_drawing_count( b, aType ) : 0;
}


/**
 * Numeric fields of kp_text_props, or null if the item cannot be edited:
 * 0 role, 1 layer, 2 width, 3 height, 4 thickness, 5 angle, 6 h_align, 7 v_align,
 * 8 bold, 9 italic, 10 mirrored, 11 knockout, 12 visible.
 */
JNI_FN( jdoubleArray, docTextPropsNumbers )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jintArray aItem )
{
    kp_doc*         doc = ptr<kp_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );
    kp_item         item = {};
    kp_text_props   p = {};

    if( !doc || !b || !readItem( aEnv, aItem, item ) || kp_doc_text_props( doc, b, &item, &p ) == 0 )
        return nullptr;

    const double out[13] = {
        static_cast<double>( p.role ),
        static_cast<double>( p.layer ),
        p.width,
        p.height,
        p.thickness,
        p.angle,
        static_cast<double>( p.h_align ),
        static_cast<double>( p.v_align ),
        p.bold != 0 ? 1.0 : 0.0,
        p.italic != 0 ? 1.0 : 0.0,
        static_cast<double>( p.mirrored ),
        p.knockout != 0 ? 1.0 : 0.0,
        p.visible != 0 ? 1.0 : 0.0,
    };
    return toJDoubleArray( aEnv, out, 13 );
}


JNI_FN( jstring, docTextPropsText )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jintArray aItem )
{
    kp_doc*         doc = ptr<kp_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );
    kp_item         item = {};
    kp_text_props   p = {};

    if( !doc || !b || !readItem( aEnv, aItem, item ) || kp_doc_text_props( doc, b, &item, &p ) == 0 )
        return nullptr;

    return toJString( aEnv, p.text ? p.text : "" );
}


JNI_FN( void, editAddText )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jdouble aX, jdouble aY, jstring aText,
                             jintArray aInts, jdoubleArray aDoubles )
{
    kp_doc*         doc = ptr<kp_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );
    std::string     textStorage;
    kp_text_props   p = {};
    const bool      hasProps = readTextProps( aEnv, aText, aInts, aDoubles, textStorage, p );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b && hasProps ? kp_edit_add_text( doc, b, aX, aY, &p, aErr, aSize ) : 0; } );
}


JNI_FN( void, editSetText )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jintArray aItem, jstring aText,
                             jintArray aInts, jdoubleArray aDoubles )
{
    kp_doc*         doc = ptr<kp_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );
    kp_item         item = {};
    const bool      hasItem = readItem( aEnv, aItem, item );
    std::string     textStorage;
    kp_text_props   p = {};
    const bool      hasProps = readTextProps( aEnv, aText, aInts, aDoubles, textStorage, p );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b && hasItem && hasProps ? kp_edit_set_text( doc, b, &item, &p, aErr, aSize ) : 0; } );
}


/**
 * Numeric fields of kp_shape_props, or null if the item cannot be edited:
 * 0 kind, 1 layer, 2 width, 3 filled (0/1).
 */
JNI_FN( jdoubleArray, docShapeProps )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jintArray aItem )
{
    kp_doc*         doc = ptr<kp_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );
    kp_item         item = {};
    kp_shape_props  p = {};

    if( !doc || !b || !readItem( aEnv, aItem, item ) || kp_doc_shape_props( doc, b, &item, &p ) == 0 )
        return nullptr;

    const double out[4] = {
        static_cast<double>( p.kind ),
        static_cast<double>( p.layer ),
        p.width,
        p.filled != 0 ? 1.0 : 0.0,
    };
    return toJDoubleArray( aEnv, out, 4 );
}


JNI_FN( void, editAddShape )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jdoubleArray aXy, jint aKind,
                              jint aLayer, jdouble aWidth, jboolean aFilled )
{
    kp_doc*                   doc = ptr<kp_doc>( aDoc );
    const kp_board*           b = boardPtr( aBoard );
    const std::vector<double> xy = fromJDoubleArray( aEnv, aXy );
    const int32_t             points = static_cast<int32_t>( xy.size() / 2 );
    kp_shape_props            p = {};
    p.kind = aKind;
    p.layer = aLayer;
    p.width = aWidth;
    p.filled = aFilled ? 1 : 0;

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b ? kp_edit_add_shape( doc, b, xy.data(), points, &p, aErr, aSize ) : 0; } );
}


JNI_FN( void, editSetShape )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jintArray aItem, jint aLayer,
                              jdouble aWidth, jboolean aFilled )
{
    kp_doc*         doc = ptr<kp_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );
    kp_item         item = {};
    const bool      hasItem = readItem( aEnv, aItem, item );
    kp_shape_props  p = {};
    p.layer = aLayer;
    p.width = aWidth;
    p.filled = aFilled ? 1 : 0;

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b && hasItem ? kp_edit_set_shape( doc, b, &item, &p, aErr, aSize ) : 0; } );
}
