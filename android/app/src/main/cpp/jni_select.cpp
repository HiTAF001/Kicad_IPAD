/*
 * Netloom - PCB design for Android
 * Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
 *
 * JNI bindings for several items at once: rectangle selection, group edits, flipping to the
 * back side, the clipboard and cross-probing between the schematic and the board.
 */
#include "jni_util.h"

#include <algorithm>
#include <string>
#include <vector>

using namespace jni;

namespace
{

constexpr int32_t MAX_RECT_ITEMS = 4096;

} // namespace


/** Items in a rectangle, 5 ints each (type, index, footprint, net, layer). */
JNI_FN( jintArray, boardPickRect )( JNIEnv* aEnv, jclass, jlong aBoard, jdouble aX0, jdouble aY0, jdouble aX1,
                                    jdouble aY1, jboolean aInside, jbyteArray aVisible, jint aHiddenKinds,
                                    jboolean aFlipped )
{
    const kp_board* b = boardPtr( aBoard );

    if( !b )
        return toJIntArray( aEnv, nullptr, 0 );

    const std::vector<uint8_t> vis = fromJByteArrayU8( aEnv, aVisible );
    std::vector<kp_item>       out( MAX_RECT_ITEMS );
    const int32_t              n = kp_board_pick_rect( b, aX0, aY0, aX1, aY1, aInside ? 1 : 0, vis.data(),
                                                       static_cast<int32_t>( vis.size() ),
                                                       static_cast<uint32_t>( aHiddenKinds ), aFlipped ? 1 : 0,
                                                       out.data(), MAX_RECT_ITEMS );
    return writeItems( aEnv, out.data(), static_cast<size_t>( std::clamp( n, 0, MAX_RECT_ITEMS ) ) );
}


/** Where a board selection rotates and flips, as 2 doubles, or null. */
JNI_FN( jdoubleArray, boardSelectionCentre )( JNIEnv* aEnv, jclass, jlong aBoard, jintArray aItems )
{
    const kp_board*            b = boardPtr( aBoard );
    const std::vector<kp_item> items = readItems( aEnv, aItems );
    double                     xy[2] = {};

    if( !b || items.empty()
        || !kp_board_selection_centre( b, items.data(), static_cast<int32_t>( items.size() ), &xy[0], &xy[1] ) )
        return nullptr;

    return toJDoubleArray( aEnv, xy, 2 );
}


JNI_FN( void, editMoveItems )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jintArray aItems, jdouble aDx,
                               jdouble aDy )
{
    kp_doc*                    doc = ptr<kp_doc>( aDoc );
    const kp_board*            b = boardPtr( aBoard );
    const std::vector<kp_item> items = readItems( aEnv, aItems );

    edit( aEnv,
          [&]( char* aErr, size_t aSize )
          {
              return doc && b ? kp_edit_move_items( doc, b, items.data(), static_cast<int32_t>( items.size() ), aDx,
                                                    aDy, aErr, aSize )
                              : 0;
          } );
}


JNI_FN( void, editRotateItems )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jintArray aItems, jdouble aCx,
                                 jdouble aCy, jdouble aDegrees )
{
    kp_doc*                    doc = ptr<kp_doc>( aDoc );
    const kp_board*            b = boardPtr( aBoard );
    const std::vector<kp_item> items = readItems( aEnv, aItems );

    edit( aEnv,
          [&]( char* aErr, size_t aSize )
          {
              return doc && b ? kp_edit_rotate_items( doc, b, items.data(), static_cast<int32_t>( items.size() ), aCx,
                                                      aCy, aDegrees, aErr, aSize )
                              : 0;
          } );
}


JNI_FN( void, editFlipItems )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jintArray aItems, jdouble aCx,
                               jdouble aCy, jint aDirection )
{
    kp_doc*                    doc = ptr<kp_doc>( aDoc );
    const kp_board*            b = boardPtr( aBoard );
    const std::vector<kp_item> items = readItems( aEnv, aItems );

    edit( aEnv,
          [&]( char* aErr, size_t aSize )
          {
              return doc && b ? kp_edit_flip_items( doc, b, items.data(), static_cast<int32_t>( items.size() ), aCx,
                                                    aCy, aDirection, aErr, aSize )
                              : 0;
          } );
}


JNI_FN( void, editDeleteItems )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jintArray aItems )
{
    kp_doc*                    doc = ptr<kp_doc>( aDoc );
    const kp_board*            b = boardPtr( aBoard );
    const std::vector<kp_item> items = readItems( aEnv, aItems );

    edit( aEnv,
          [&]( char* aErr, size_t aSize )
          {
              return doc && b ? kp_edit_delete_items( doc, b, items.data(), static_cast<int32_t>( items.size() ), aErr,
                                                      aSize )
                              : 0;
          } );
}


JNI_FN( void, editPlaceFootprint )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jbyteArray aLibBytes,
                                    jstring aFpid, jdouble aX, jdouble aY, jdouble aAngle, jboolean aBack,
                                    jstring aReference, jstring aValue )
{
    kp_doc*           doc = ptr<kp_doc>( aDoc );
    const kp_board*   b = boardPtr( aBoard );
    ByteView          lib( aEnv, aLibBytes );
    const bool        hasFpid = aFpid != nullptr;
    const bool        hasRef = aReference != nullptr;
    const bool        hasVal = aValue != nullptr;
    const std::string fpid = hasFpid ? fromJString( aEnv, aFpid ) : std::string();
    const std::string ref = hasRef ? fromJString( aEnv, aReference ) : std::string();
    const std::string val = hasVal ? fromJString( aEnv, aValue ) : std::string();

    edit( aEnv,
          [&]( char* aErr, size_t aSize )
          {
              return doc && b && !lib.empty()
                         ? kp_edit_place_footprint( doc, b, lib.data(), lib.size(), hasFpid ? fpid.c_str() : nullptr,
                                                    aX, aY, aAngle, aBack ? 1 : 0, hasRef ? ref.c_str() : nullptr,
                                                    hasVal ? val.c_str() : nullptr, aErr, aSize )
                         : 0;
          } );
}


JNI_FN( void, schEditRotateItems )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jintArray aItems )
{
    kp_sch_doc*                doc = ptr<kp_sch_doc>( aDoc );
    const kp_board*            b = boardPtr( aBoard );
    const std::vector<kp_item> items = readItems( aEnv, aItems );

    edit( aEnv,
          [&]( char* aErr, size_t aSize )
          {
              return doc && b ? kp_sch_edit_rotate_items( doc, b, items.data(), static_cast<int32_t>( items.size() ),
                                                          aErr, aSize )
                              : 0;
          } );
}


JNI_FN( void, schEditMirrorItems )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jintArray aItems,
                                    jboolean aMirrorX )
{
    kp_sch_doc*                doc = ptr<kp_sch_doc>( aDoc );
    const kp_board*            b = boardPtr( aBoard );
    const std::vector<kp_item> items = readItems( aEnv, aItems );

    edit( aEnv,
          [&]( char* aErr, size_t aSize )
          {
              return doc && b ? kp_sch_edit_mirror_items( doc, b, items.data(), static_cast<int32_t>( items.size() ),
                                                          aMirrorX ? 1 : 0, aErr, aSize )
                              : 0;
          } );
}


/** KP_CLIP_* of clipboard text. */
JNI_FN( jint, clipboardKind )( JNIEnv* aEnv, jclass, jstring aText )
{
    if( !aText )
        return KP_CLIP_NONE;

    const std::string text = fromJString( aEnv, aText );
    return kp_clipboard_kind( text.data(), text.size() );
}


/** KiCad clipboard text of board items, or null. */
JNI_FN( jstring, docCopy )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jintArray aItems, jdouble aX,
                            jdouble aY )
{
    kp_doc*                    doc = ptr<kp_doc>( aDoc );
    const kp_board*            b = boardPtr( aBoard );
    const std::vector<kp_item> items = readItems( aEnv, aItems );
    size_t                     length = 0;

    if( !doc || !b || items.empty() )
        return nullptr;

    const char* text = kp_doc_copy( doc, b, items.data(), static_cast<int32_t>( items.size() ), aX, aY, &length );
    return text ? toJString( aEnv, text, length ) : nullptr;
}


/** KiCad clipboard text of schematic items, or null. */
JNI_FN( jstring, schDocCopy )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jintArray aItems, jdouble aX,
                               jdouble aY )
{
    kp_sch_doc*                doc = ptr<kp_sch_doc>( aDoc );
    const kp_board*            b = boardPtr( aBoard );
    const std::vector<kp_item> items = readItems( aEnv, aItems );
    size_t                     length = 0;

    if( !doc || !b || items.empty() )
        return nullptr;

    const char* text = kp_sch_doc_copy( doc, b, items.data(), static_cast<int32_t>( items.size() ), aX, aY,
                                        &length );
    return text ? toJString( aEnv, text, length ) : nullptr;
}


/** Paste into a board: 2 ints, the number of items added and the document position of the first. */
JNI_FN( jintArray, editPaste )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jstring aText, jdouble aX,
                                jdouble aY )
{
    kp_doc*           doc = ptr<kp_doc>( aDoc );
    const kp_board*   b = boardPtr( aBoard );
    const std::string text = aText ? fromJString( aEnv, aText ) : std::string();
    int32_t           result[2] = { 0, -1 };

    edit( aEnv,
          [&]( char* aErr, size_t aSize )
          {
              result[0] = doc && b ? kp_edit_paste( doc, b, text.data(), text.size(), aX, aY, &result[1], aErr, aSize )
                                   : 0;
              return result[0];
          } );

    if( result[0] <= 0 )
        return nullptr; // the exception is pending

    return toJIntArray( aEnv, result, 2 );
}


/** Paste into the open sheet: 2 ints as editPaste. */
JNI_FN( jintArray, schEditPaste )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jstring aText, jdouble aX,
                                   jdouble aY )
{
    kp_sch_doc*       doc = ptr<kp_sch_doc>( aDoc );
    const kp_board*   b = boardPtr( aBoard );
    const std::string text = aText ? fromJString( aEnv, aText ) : std::string();
    int32_t           result[2] = { 0, -1 };

    edit( aEnv,
          [&]( char* aErr, size_t aSize )
          {
              result[0] = doc && b ? kp_sch_edit_paste( doc, b, text.data(), text.size(), aX, aY, &result[1], aErr,
                                                        aSize )
                                   : 0;
              return result[0];
          } );

    if( result[0] <= 0 )
        return nullptr; // the exception is pending

    return toJIntArray( aEnv, result, 2 );
}


/** Board items made from document items at or after first, 5 ints each. */
JNI_FN( jintArray, boardItemsSince )( JNIEnv* aEnv, jclass, jlong aBoard, jint aFirst )
{
    const kp_board* b = boardPtr( aBoard );

    if( !b || aFirst < 0 )
        return toJIntArray( aEnv, nullptr, 0 );

    std::vector<kp_item> out( MAX_RECT_ITEMS );
    const int32_t        n = kp_board_items_since( b, aFirst, out.data(), MAX_RECT_ITEMS );
    return writeItems( aEnv, out.data(), static_cast<size_t>( std::clamp( n, 0, MAX_RECT_ITEMS ) ) );
}


/** The board footprint of a schematic symbol, -1 if none. */
JNI_FN( jint, crossFootprint )( JNIEnv*, jclass, jlong aPcb, jlong aSch, jint aSheet, jint aSymbol )
{
    const kp_board* pcb = boardPtr( aPcb );
    const kp_board* sch = boardPtr( aSch );
    return pcb && sch ? kp_cross_footprint( pcb, sch, aSheet, aSymbol ) : -1;
}


/** The symbols of a board footprint as sheet, symbol pairs. */
JNI_FN( jintArray, crossSymbols )( JNIEnv* aEnv, jclass, jlong aPcb, jlong aSch, jint aFootprint )
{
    const kp_board* pcb = boardPtr( aPcb );
    const kp_board* sch = boardPtr( aSch );

    if( !pcb || !sch )
        return toJIntArray( aEnv, nullptr, 0 );

    constexpr int32_t    MAX_UNITS = 64;
    int32_t              sheets[MAX_UNITS] = {};
    int32_t              symbols[MAX_UNITS] = {};
    const int32_t        n = std::clamp( kp_cross_symbols( pcb, sch, aFootprint, sheets, symbols, MAX_UNITS ), 0,
                                         MAX_UNITS );
    std::vector<int32_t> pairs;

    for( int32_t i = 0; i < n; ++i )
    {
        pairs.push_back( sheets[i] );
        pairs.push_back( symbols[i] );
    }

    return toJIntArray( aEnv, pairs );
}
