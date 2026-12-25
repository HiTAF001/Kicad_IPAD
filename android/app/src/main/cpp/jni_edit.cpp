/*
 * Netloom - PCB design for Android
 * Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
 *
 * JNI bindings for board and schematic editing documents, pencil routing, design rule check,
 * fabrication outputs and Update PCB from Schematic.
 */
#include "jni_util.h"

#include <algorithm>
#include <string>
#include <vector>

using namespace jni;


// ---- Board document (kp_doc) -------------------------------------------------------------

JNI_FN( jlong, docCreate )( JNIEnv* aEnv, jclass, jbyteArray aBytes )
{
    ByteView bytes( aEnv, aBytes );
    char     error[1024] = "";
    kp_doc*  doc = bytes.empty() ? nullptr : kp_doc_create( bytes.data(), bytes.size(), error, sizeof( error ) );

    if( !doc )
    {
        throwNetloom( aEnv, error[0] ? error : "The file could not be opened." );
        return 0;
    }

    return handle( doc );
}


JNI_FN( jlong, docCreateNew )( JNIEnv* aEnv, jclass, jint aLayers )
{
    char    error[1024] = "";
    kp_doc* doc = kp_doc_create_new_board( aLayers, error, sizeof( error ) );

    if( !doc )
    {
        throwNetloom( aEnv, error[0] ? error : "The board could not be built." );
        return 0;
    }

    return handle( doc );
}


JNI_FN( void, docFree )( JNIEnv*, jclass, jlong aDoc )
{
    if( auto* doc = ptr<kp_doc>( aDoc ) )
        kp_doc_free( doc );
}


JNI_FN( jlong, docBoard )( JNIEnv* aEnv, jclass, jlong aDoc )
{
    kp_doc*   doc = ptr<kp_doc>( aDoc );
    char      error[1024] = "";
    kp_board* b = doc ? kp_board_load_doc( doc, error, sizeof( error ) ) : nullptr;
    return wrap( aEnv, b, error, "The board could not be built." );
}


JNI_FN( jbyteArray, docText )( JNIEnv* aEnv, jclass, jlong aDoc )
{
    kp_doc* doc = ptr<kp_doc>( aDoc );

    if( !doc )
        return toJByteArray( aEnv, nullptr, 0 );

    size_t      len = 0;
    const char* text = kp_doc_text( doc, &len );
    return toJByteArray( aEnv, text, text ? len : 0 );
}


/** Bitmask: 1 = modified, 2 = canUndo, 4 = canRedo. */
JNI_FN( jint, docFlags )( JNIEnv*, jclass, jlong aDoc )
{
    const kp_doc* doc = ptr<kp_doc>( aDoc );

    if( !doc )
        return 0;

    int32_t flags = 0;

    if( kp_doc_modified( doc ) != 0 )
        flags |= 1;

    if( kp_doc_can_undo( doc ) != 0 )
        flags |= 2;

    if( kp_doc_can_redo( doc ) != 0 )
        flags |= 4;

    return flags;
}


/** 2 strings: undo label, redo label. */
JNI_FN( jobjectArray, docLabels )( JNIEnv* aEnv, jclass, jlong aDoc )
{
    kp_doc*                  doc = ptr<kp_doc>( aDoc );
    std::vector<std::string> out( 2 );

    if( doc )
    {
        // Both labels come back in the same scratch buffer: copy each one before asking for the other
        const char* u = kp_doc_undo_label( doc );
        out[0] = u ? u : "";
        const char* r = kp_doc_redo_label( doc );
        out[1] = r ? r : "";
    }

    return toJStringArray( aEnv, out );
}


JNI_FN( void, docMarkSaved )( JNIEnv*, jclass, jlong aDoc )
{
    if( auto* doc = ptr<kp_doc>( aDoc ) )
        kp_doc_mark_saved( doc );
}


JNI_FN( void, docMarkUnsaved )( JNIEnv*, jclass, jlong aDoc )
{
    if( auto* doc = ptr<kp_doc>( aDoc ) )
        kp_doc_mark_unsaved( doc );
}


JNI_FN( jboolean, docUndo )( JNIEnv*, jclass, jlong aDoc )
{
    kp_doc* doc = ptr<kp_doc>( aDoc );
    return doc && kp_doc_undo( doc ) != 0 ? JNI_TRUE : JNI_FALSE;
}


JNI_FN( jboolean, docRedo )( JNIEnv*, jclass, jlong aDoc )
{
    kp_doc* doc = ptr<kp_doc>( aDoc );
    return doc && kp_doc_redo( doc ) != 0 ? JNI_TRUE : JNI_FALSE;
}


JNI_FN( jboolean, docIsCurrent )( JNIEnv*, jclass, jlong aDoc, jlong aBoard )
{
    const kp_doc*   doc = ptr<kp_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );
    return doc && b && kp_doc_board_current( doc, b ) != 0 ? JNI_TRUE : JNI_FALSE;
}


// ---- Board edits (kp_edit_*) -------------------------------------------------------------

JNI_FN( void, editMoveFootprint )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jint aFootprint, jdouble aDx,
                                   jdouble aDy )
{
    kp_doc*         doc = ptr<kp_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b ? kp_edit_move_footprint( doc, b, aFootprint, aDx, aDy, aErr, aSize ) : 0; } );
}


JNI_FN( void, editRotateFootprint )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jint aFootprint, jdouble aDegrees )
{
    kp_doc*         doc = ptr<kp_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b ? kp_edit_rotate_footprint( doc, b, aFootprint, aDegrees, aErr, aSize ) : 0; } );
}


JNI_FN( void, editDelete )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jintArray aItem )
{
    kp_doc*         doc = ptr<kp_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );
    kp_item         item = {};
    const bool      hasItem = readItem( aEnv, aItem, item );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b && hasItem ? kp_edit_delete( doc, b, &item, aErr, aSize ) : 0; } );
}


JNI_FN( void, editSetField )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jint aFootprint, jstring aField,
                              jstring aValue )
{
    kp_doc*           doc = ptr<kp_doc>( aDoc );
    const kp_board*   b = boardPtr( aBoard );
    const std::string field = fromJString( aEnv, aField );
    const std::string value = fromJString( aEnv, aValue );

    edit( aEnv,
          [&]( char* aErr, size_t aSize )
          {
              return doc && b ? kp_edit_set_field( doc, b, aFootprint, field.c_str(), value.c_str(), aErr, aSize ) : 0;
          } );
}


JNI_FN( void, editSetRefValue )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jint aFootprint, jstring aReference,
                                 jstring aValue )
{
    kp_doc*           doc = ptr<kp_doc>( aDoc );
    const kp_board*   b = boardPtr( aBoard );
    const bool        hasRef = aReference != nullptr;
    const bool        hasVal = aValue != nullptr;
    const std::string ref = hasRef ? fromJString( aEnv, aReference ) : std::string();
    const std::string val = hasVal ? fromJString( aEnv, aValue ) : std::string();

    edit( aEnv,
          [&]( char* aErr, size_t aSize )
          {
              return doc && b ? kp_edit_set_ref_value( doc, b, aFootprint, hasRef ? ref.c_str() : nullptr,
                                                       hasVal ? val.c_str() : nullptr, aErr, aSize )
                              : 0;
          } );
}


JNI_FN( void, editSetTrackWidth )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jintArray aItem, jdouble aWidth )
{
    kp_doc*         doc = ptr<kp_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );
    kp_item         item = {};
    const bool      hasItem = readItem( aEnv, aItem, item );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b && hasItem ? kp_edit_set_track_width( doc, b, &item, aWidth, aErr, aSize ) : 0; } );
}


JNI_FN( void, editSetVia )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jint aVia, jdouble aSize, jdouble aDrill )
{
    kp_doc*         doc = ptr<kp_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );

    edit( aEnv, [&]( char* aErr, size_t aSizeErr )
          { return doc && b ? kp_edit_set_via( doc, b, aVia, aSize, aDrill, aErr, aSizeErr ) : 0; } );
}


JNI_FN( void, editAddTrack )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jdouble aX1, jdouble aY1, jdouble aX2,
                              jdouble aY2, jdouble aWidth, jint aSlot, jint aNet )
{
    kp_doc*         doc = ptr<kp_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );

    edit( aEnv,
          [&]( char* aErr, size_t aSize )
          {
              return doc && b ? kp_edit_add_track( doc, b, aX1, aY1, aX2, aY2, aWidth, aSlot, aNet, aErr, aSize ) : 0;
          } );
}


JNI_FN( void, editAddVia )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jdouble aX, jdouble aY, jdouble aSize,
                            jdouble aDrill, jint aNet )
{
    kp_doc*         doc = ptr<kp_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );

    edit( aEnv, [&]( char* aErr, size_t aSizeErr )
          { return doc && b ? kp_edit_add_via( doc, b, aX, aY, aSize, aDrill, aNet, aErr, aSizeErr ) : 0; } );
}


JNI_FN( void, editAddRoute )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jlong aRoute )
{
    kp_doc*         doc = ptr<kp_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );
    const kp_route* r = ptr<kp_route>( aRoute );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b && r ? kp_edit_add_route( doc, b, r, aErr, aSize ) : 0; } );
}


JNI_FN( void, editAddOutline )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jdoubleArray aXy )
{
    kp_doc*                   doc = ptr<kp_doc>( aDoc );
    const kp_board*           b = boardPtr( aBoard );
    const std::vector<double> xy = fromJDoubleArray( aEnv, aXy );
    const int32_t             points = static_cast<int32_t>( xy.size() / 2 );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b ? kp_edit_add_outline( doc, b, xy.data(), points, aErr, aSize ) : 0; } );
}


JNI_FN( void, editStartBoard )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jint aCopperLayers, jdouble aWidth, jdouble aHeight )
{
    kp_doc*         doc = ptr<kp_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b ? kp_edit_start_board( doc, b, aCopperLayers, aWidth, aHeight, aErr, aSize ) : 0; } );
}


JNI_FN( void, editAddFootprint )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jbyteArray aLibBytes, jstring aFpid,
                                  jdouble aX, jdouble aY, jdouble aAngle, jstring aReference, jstring aValue )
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
                         ? kp_edit_add_footprint( doc, b, lib.data(), lib.size(), hasFpid ? fpid.c_str() : nullptr, aX,
                                                  aY, aAngle, hasRef ? ref.c_str() : nullptr,
                                                  hasVal ? val.c_str() : nullptr, aErr, aSize )
                         : 0;
          } );
}


JNI_FN( void, editApplyUpdate )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jlong aUpdate )
{
    kp_doc*              doc = ptr<kp_doc>( aDoc );
    const kp_board*      b = boardPtr( aBoard );
    const kp_pcb_update* u = ptr<kp_pcb_update>( aUpdate );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b && u ? kp_edit_apply_pcb_update( doc, b, u, aErr, aSize ) : 0; } );
}


// ---- Pencil routing (kp_route_*) ---------------------------------------------------------

JNI_FN( jlong, routeBuild )( JNIEnv* aEnv, jclass, jlong aBoard, jfloatArray aXy, jint aSlot, jdouble aWidth,
                             jdouble aTolerance, jdouble aSnapRadius, jdouble aViaSize, jdouble aViaDrill,
                             jdouble aClearance, jboolean aShove )
{
    kp_board*                b = boardPtr( aBoard );
    const std::vector<float> xy = fromJFloatArray( aEnv, aXy );
    const int32_t            points = static_cast<int32_t>( xy.size() / 2 );

    if( !b || points < 2 )
        return 0;

    kp_route* r = kp_route_build( b, xy.data(), points, aSlot, aWidth, aTolerance, aSnapRadius, aViaSize, aViaDrill,
                                  aClearance, aShove ? 1 : 0 );
    return handle( r );
}


/** Both tracks of a differential pair; a width or gap of 0 is that of its net class (boardSetRules). */
JNI_FN( jlong, routeBuildPair )( JNIEnv* aEnv, jclass, jlong aBoard, jfloatArray aXy, jint aSlot, jdouble aWidth,
                                 jdouble aGap, jdouble aTolerance, jdouble aSnapRadius, jdouble aViaSize,
                                 jdouble aViaDrill, jboolean aShove )
{
    kp_board*                b = boardPtr( aBoard );
    const std::vector<float> xy = fromJFloatArray( aEnv, aXy );
    const int32_t            points = static_cast<int32_t>( xy.size() / 2 );

    if( !b || points < 2 )
        return 0;

    return handle( kp_route_build_pair( b, xy.data(), points, aSlot, aWidth, aGap, aTolerance, aSnapRadius, aViaSize,
                                        aViaDrill, -1.0, aShove ? 1 : 0 ) );
}


JNI_FN( void, boardSetRules )( JNIEnv* aEnv, jclass, jlong aBoard, jbyteArray aProject, jbyteArray aCustom )
{
    ByteView project( aEnv, aProject ), custom( aEnv, aCustom );

    if( kp_board* b = boardPtr( aBoard ) )
        kp_board_set_rules( b, project.size() > 0 ? project.data() : nullptr, project.size(),
                            custom.size() > 0 ? custom.data() : nullptr, custom.size() );
}


JNI_FN( void, routeFree )( JNIEnv*, jclass, jlong aRoute )
{
    if( auto* r = ptr<kp_route>( aRoute ) )
        kp_route_free( r );
}


/**
 * All 19 fields of kp_route_info in declaration order:
 * 0 ok, 1 blocked, 2 net, 3 start_kind, 4 end_kind, 5 start_via, 6 end_via, 7 shorts,
 * 8 too_close, 9 track_count, 10 via_count, 11 conflict_count, 12 length, 13 shoved_lines,
 * 14 shoved_tracks, 15 partner, 16 partner_length, 17 width, 18 gap.
 */
JNI_FN( jdoubleArray, routeInfo )( JNIEnv* aEnv, jclass, jlong aRoute )
{
    const kp_route* r = ptr<kp_route>( aRoute );
    kp_route_info   info = {};

    if( r )
        kp_route_get_info( r, &info );

    const double out[19] = {
        static_cast<double>( info.ok ),             static_cast<double>( info.blocked ),
        static_cast<double>( info.net ),            static_cast<double>( info.start_kind ),
        static_cast<double>( info.end_kind ),       static_cast<double>( info.start_via ),
        static_cast<double>( info.end_via ),        static_cast<double>( info.shorts ),
        static_cast<double>( info.too_close ),      static_cast<double>( info.track_count ),
        static_cast<double>( info.via_count ),      static_cast<double>( info.conflict_count ),
        info.length,                                static_cast<double>( info.shoved_lines ),
        static_cast<double>( info.shoved_tracks ),  static_cast<double>( info.partner ),
        info.partner_length,                        info.width,
        info.gap
    };

    return toJDoubleArray( aEnv, out, 19 );
}


JNI_FN( jstring, routeMessage )( JNIEnv* aEnv, jclass, jlong aRoute )
{
    const kp_route* r = ptr<kp_route>( aRoute );
    return toJString( aEnv, r ? kp_route_message( r ) : "" );
}


/**
 * Route preview geometry selected by what:
 * 0 tracks (x1,y1,x2,y2), 1 vias (x,y,diameter), 2 conflicts (x,y,shorts),
 * 3 anchors (x,y), 4 shoved (x1,y1,x2,y2,width).
 */
JNI_FN( jfloatArray, routeShapes )( JNIEnv* aEnv, jclass, jlong aRoute, jint aWhat )
{
    const kp_route* r = ptr<kp_route>( aRoute );

    if( !r )
        return toJFloatArray( aEnv, nullptr, 0 );

    size_t       count = 0;
    const float* data = nullptr;

    switch( aWhat )
    {
    case 0: data = kp_route_tracks( r, &count ); break;
    case 1: data = kp_route_vias( r, &count ); break;
    case 2: data = kp_route_conflicts( r, &count ); break;
    case 3: data = kp_route_anchors( r, &count ); break;
    case 4: data = kp_route_shoved( r, &count ); break;
    default: break;
    }

    return toJFloatArray( aEnv, data, data ? count : 0 );
}


JNI_FN( jintArray, routeShovedOld )( JNIEnv* aEnv, jclass, jlong aRoute )
{
    const kp_route* r = ptr<kp_route>( aRoute );

    if( !r )
        return toJIntArray( aEnv, nullptr, 0 );

    size_t         count = 0;
    const int32_t* data = kp_route_shoved_old( r, &count );
    return toJIntArray( aEnv, data, data ? count : 0 );
}


// ---- Design rule check (kp_drc_*) --------------------------------------------------------

JNI_FN( jlong, drcRun )( JNIEnv* aEnv, jclass, jlong aBoard, jbyteArray aProjectJson, jbyteArray aRules )
{
    const kp_board* b = boardPtr( aBoard );

    if( !b )
        return 0;

    ByteView pro( aEnv, aProjectJson );
    ByteView dru( aEnv, aRules );
    kp_drc*  d = kp_board_drc_rules( b, pro.size() > 0 ? pro.data() : nullptr, pro.size(),
                                     dru.size() > 0 ? dru.data() : nullptr, dru.size(), 0 );
    return handle( d );
}


JNI_FN( void, drcFree )( JNIEnv*, jclass, jlong aDrc )
{
    if( auto* d = ptr<kp_drc>( aDrc ) )
        kp_drc_free( d );
}


/**
 * 17 doubles per DRC item in kp_drc_item declaration order:
 * 0 code, 1 severity, 2 x, 3 y, 4 layer_slot,
 * 5..9 item a (type, index, footprint, net, layer),
 * 10..14 item b (type, index, footprint, net, layer),
 * 15 actual, 16 required.
 */
JNI_FN( jdoubleArray, drcItems )( JNIEnv* aEnv, jclass, jlong aDrc )
{
    const kp_drc*       d = ptr<kp_drc>( aDrc );
    std::vector<double> out;

    if( d )
    {
        const int32_t count = kp_drc_count( d );
        out.reserve( static_cast<size_t>( std::max( count, 0 ) ) * 17 );

        for( int32_t i = 0; i < count; i++ )
        {
            kp_drc_item it = {};
            kp_drc_get( d, i, &it );
            out.push_back( static_cast<double>( it.code ) );
            out.push_back( static_cast<double>( it.severity ) );
            out.push_back( it.x );
            out.push_back( it.y );
            out.push_back( static_cast<double>( it.layer_slot ) );
            out.push_back( static_cast<double>( it.a.type ) );
            out.push_back( static_cast<double>( it.a.index ) );
            out.push_back( static_cast<double>( it.a.footprint ) );
            out.push_back( static_cast<double>( it.a.net ) );
            out.push_back( static_cast<double>( it.a.layer ) );
            out.push_back( static_cast<double>( it.b.type ) );
            out.push_back( static_cast<double>( it.b.index ) );
            out.push_back( static_cast<double>( it.b.footprint ) );
            out.push_back( static_cast<double>( it.b.net ) );
            out.push_back( static_cast<double>( it.b.layer ) );
            out.push_back( it.actual );
            out.push_back( it.required );
        }
    }

    return toJDoubleArray( aEnv, out );
}


/** One message per DRC item, followed by the DRC note as the last element. */
JNI_FN( jobjectArray, drcTexts )( JNIEnv* aEnv, jclass, jlong aDrc )
{
    const kp_drc*            d = ptr<kp_drc>( aDrc );
    std::vector<std::string> out;

    if( d )
    {
        const int32_t count = kp_drc_count( d );
        out.reserve( static_cast<size_t>( std::max( count, 0 ) ) + 1 );

        for( int32_t i = 0; i < count; i++ )
        {
            const char* msg = kp_drc_message( d, i );
            out.emplace_back( msg ? msg : "" );
        }

        const char* note = kp_drc_note( d );
        out.emplace_back( note ? note : "" );
    }
    else
    {
        out.emplace_back( "" );
    }

    return toJStringArray( aEnv, out );
}


/** 4 doubles: error count, warning count, rules source (KP_RULES_*), run time in ms. */
JNI_FN( jdoubleArray, drcSummary )( JNIEnv* aEnv, jclass, jlong aDrc )
{
    const kp_drc* d = ptr<kp_drc>( aDrc );
    double        out[4] = {};

    if( d )
    {
        out[0] = static_cast<double>( kp_drc_error_count( d ) );
        out[1] = static_cast<double>( kp_drc_warning_count( d ) );
        out[2] = static_cast<double>( kp_drc_rules_source( d ) );
        out[3] = kp_drc_ms( d );
    }

    return toJDoubleArray( aEnv, out, 4 );
}


/** 2 strings per DRC code: key, translated title. */
JNI_FN( jobjectArray, drcTitles )( JNIEnv* aEnv, jclass )
{
    const int32_t            count = kp_drc_code_count();
    std::vector<std::string> out;
    out.reserve( static_cast<size_t>( std::max( count, 0 ) ) * 2 );

    for( int32_t i = 0; i < count; i++ )
    {
        const char* key = kp_drc_key( i );
        const char* title = kp_drc_title( i );
        out.emplace_back( key ? key : "" );
        out.emplace_back( title ? title : "" );
    }

    return toJStringArray( aEnv, out );
}


// ---- Electrical rules check (kp_erc_*) ---------------------------------------------------

/** Run schematic ERC on a schematic board with optional .kicad_pro bytes. */
JNI_FN( jlong, ercRun )( JNIEnv* aEnv, jclass, jlong aBoard, jbyteArray aProjectJson )
{
    const kp_board* b = boardPtr( aBoard );

    if( !b )
        return 0;

    ByteView pro( aEnv, aProjectJson );
    kp_erc*  e = kp_sch_erc( b, pro.size() > 0 ? pro.data() : nullptr, pro.size() );
    return handle( e );
}


JNI_FN( void, ercFree )( JNIEnv*, jclass, jlong aErc )
{
    if( auto* e = ptr<kp_erc>( aErc ) )
        kp_erc_free( e );
}


/**
 * 6 doubles per ERC violation in kp_erc_violation declaration order:
 * 0 code, 1 severity (KP_ERC_SEVERITY_*), 2 sheet, 3 item_count, 4 x, 5 y.
 */
JNI_FN( jdoubleArray, ercViolations )( JNIEnv* aEnv, jclass, jlong aErc )
{
    const kp_erc*       e = ptr<kp_erc>( aErc );
    std::vector<double> out;

    if( e )
    {
        const int32_t count = kp_erc_count( e );
        out.reserve( static_cast<size_t>( std::max( count, 0 ) ) * 6 );

        for( int32_t i = 0; i < count; i++ )
        {
            kp_erc_violation v = {};
            kp_erc_get( e, i, &v );
            out.push_back( static_cast<double>( v.code ) );
            out.push_back( static_cast<double>( v.severity ) );
            out.push_back( static_cast<double>( v.sheet ) );
            out.push_back( static_cast<double>( v.item_count ) );
            out.push_back( v.x );
            out.push_back( v.y );
        }
    }

    return toJDoubleArray( aEnv, out );
}


/** 2 doubles per item across all ERC violations in order: x, y (mm). */
JNI_FN( jdoubleArray, ercItemCoords )( JNIEnv* aEnv, jclass, jlong aErc )
{
    const kp_erc*       e = ptr<kp_erc>( aErc );
    std::vector<double> out;

    if( e )
    {
        const int32_t count = kp_erc_count( e );

        for( int32_t i = 0; i < count; i++ )
        {
            kp_erc_violation v = {};
            kp_erc_get( e, i, &v );

            for( int32_t j = 0; j < v.item_count; j++ )
            {
                kp_erc_item_info it = {};
                kp_erc_item( e, i, j, &it );
                out.push_back( it.x );
                out.push_back( it.y );
            }
        }
    }

    return toJDoubleArray( aEnv, out );
}


/** 2 strings per item across all ERC violations in order: description, uuid. */
JNI_FN( jobjectArray, ercItemTexts )( JNIEnv* aEnv, jclass, jlong aErc )
{
    const kp_erc*            e = ptr<kp_erc>( aErc );
    std::vector<std::string> out;

    if( e )
    {
        const int32_t count = kp_erc_count( e );

        for( int32_t i = 0; i < count; i++ )
        {
            kp_erc_violation v = {};
            kp_erc_get( e, i, &v );

            for( int32_t j = 0; j < v.item_count; j++ )
            {
                kp_erc_item_info it = {};
                kp_erc_item( e, i, j, &it );
                out.emplace_back( it.description ? it.description : "" );
                out.emplace_back( it.uuid ? it.uuid : "" );
            }
        }
    }

    return toJStringArray( aEnv, out );
}


/** One translated message per ERC violation. */
JNI_FN( jobjectArray, ercMessages )( JNIEnv* aEnv, jclass, jlong aErc )
{
    const kp_erc*            e = ptr<kp_erc>( aErc );
    std::vector<std::string> out;

    if( e )
    {
        const int32_t count = kp_erc_count( e );
        out.reserve( static_cast<size_t>( std::max( count, 0 ) ) );

        for( int32_t i = 0; i < count; i++ )
        {
            const char* msg = kp_erc_message( e, i );
            out.emplace_back( msg ? msg : "" );
        }
    }

    return toJStringArray( aEnv, out );
}


/** 4 doubles: error count, warning count, exclusion count, run time in ms. */
JNI_FN( jdoubleArray, ercSummary )( JNIEnv* aEnv, jclass, jlong aErc )
{
    const kp_erc* e = ptr<kp_erc>( aErc );
    double        out[4] = {};

    if( e )
    {
        out[0] = static_cast<double>( kp_erc_error_count( e ) );
        out[1] = static_cast<double>( kp_erc_warning_count( e ) );
        out[2] = static_cast<double>( kp_erc_exclusion_count( e ) );
        out[3] = kp_erc_ms( e );
    }

    return toJDoubleArray( aEnv, out, 4 );
}


/** 2 strings per ERC code: key, translated title. */
JNI_FN( jobjectArray, ercTitles )( JNIEnv* aEnv, jclass )
{
    const int32_t            count = kp_erc_code_count();
    std::vector<std::string> out;
    out.reserve( static_cast<size_t>( std::max( count, 0 ) ) * 2 );

    for( int32_t i = 0; i < count; i++ )
    {
        const char* key = kp_erc_key( i );
        const char* title = kp_erc_title( i );
        out.emplace_back( key ? key : "" );
        out.emplace_back( title ? title : "" );
    }

    return toJStringArray( aEnv, out );
}


// ---- Fabrication outputs (kp_fab) --------------------------------------------------------

JNI_FN( jlong, fabMake )( JNIEnv* aEnv, jclass, jlong aBoard, jstring aBaseName, jstring aDate, jboolean aUseAuxOrigin,
                          jint aPreset )
{
    const kp_board* b = boardPtr( aBoard );

    if( !b )
        return 0;

    const std::string base = fromJString( aEnv, aBaseName );
    const bool        hasDate = aDate != nullptr;
    const std::string date = hasDate ? fromJString( aEnv, aDate ) : std::string();
    kp_fab*           fab = kp_board_fab_preset( b, base.c_str(), hasDate ? date.c_str() : nullptr,
                                                 aUseAuxOrigin ? 1 : 0, aPreset );
    return handle( fab );
}


JNI_FN( void, fabFree )( JNIEnv*, jclass, jlong aFab )
{
    if( auto* fab = ptr<kp_fab>( aFab ) )
        kp_fab_free( fab );
}


JNI_FN( jboolean, fabOk )( JNIEnv*, jclass, jlong aFab )
{
    const kp_fab* fab = ptr<kp_fab>( aFab );
    return fab && kp_fab_ok( fab ) != 0 ? JNI_TRUE : JNI_FALSE;
}


/** 2 strings per fabrication file: name, kind ("gerber", "drill", "bom", "positions"). */
JNI_FN( jobjectArray, fabFiles )( JNIEnv* aEnv, jclass, jlong aFab )
{
    const kp_fab*            fab = ptr<kp_fab>( aFab );
    std::vector<std::string> out;

    if( fab )
    {
        const int32_t count = kp_fab_file_count( fab );
        out.reserve( static_cast<size_t>( std::max( count, 0 ) ) * 2 );

        for( int32_t i = 0; i < count; i++ )
        {
            const char* name = kp_fab_file_name( fab, i );
            const char* kind = kp_fab_file_kind( fab, i );
            out.emplace_back( name ? name : "" );
            out.emplace_back( kind ? kind : "" );
        }
    }

    return toJStringArray( aEnv, out );
}


JNI_FN( jbyteArray, fabFileData )( JNIEnv* aEnv, jclass, jlong aFab, jint aIndex )
{
    const kp_fab* fab = ptr<kp_fab>( aFab );

    if( !fab )
        return toJByteArray( aEnv, nullptr, 0 );

    size_t      len = 0;
    const char* data = kp_fab_file_data( fab, aIndex, &len );
    return toJByteArray( aEnv, data, data ? len : 0 );
}


JNI_FN( jbyteArray, fabZip )( JNIEnv* aEnv, jclass, jlong aFab, jboolean aBoardOnly )
{
    kp_fab* fab = ptr<kp_fab>( aFab );

    if( !fab )
        return toJByteArray( aEnv, nullptr, 0 );

    size_t      len = 0;
    const char* data = aBoardOnly ? kp_fab_zip_board( fab, &len ) : kp_fab_zip( fab, &len );
    return toJByteArray( aEnv, data, data ? len : 0 );
}


JNI_FN( jobjectArray, fabWarnings )( JNIEnv* aEnv, jclass, jlong aFab )
{
    const kp_fab*            fab = ptr<kp_fab>( aFab );
    std::vector<std::string> out;

    if( fab )
    {
        const int32_t count = kp_fab_warning_count( fab );
        out.reserve( static_cast<size_t>( std::max( count, 0 ) ) );

        for( int32_t i = 0; i < count; i++ )
        {
            const char* w = kp_fab_warning( fab, i );
            out.emplace_back( w ? w : "" );
        }
    }

    return toJStringArray( aEnv, out );
}


// ---- Schematic document (kp_sch_doc) and edits (kp_sch_edit_*) ---------------------------

JNI_FN( jlong, schDocCreate )( JNIEnv* aEnv, jclass, jobjectArray aNames, jobjectArray aDatas, jint aRoot )
{
    FileSet     files( aEnv, aNames, aDatas );
    char        error[1024] = "";
    kp_sch_doc* doc = files.get() ? kp_sch_doc_create( files.get(), files.root( aRoot ), error, sizeof( error ) )
                                  : nullptr;

    if( !doc )
    {
        throwNetloom( aEnv, error[0] ? error : "The file could not be opened." );
        return 0;
    }

    return handle( doc );
}


JNI_FN( void, schDocFree )( JNIEnv*, jclass, jlong aDoc )
{
    if( auto* doc = ptr<kp_sch_doc>( aDoc ) )
        kp_sch_doc_free( doc );
}


JNI_FN( jlong, schDocBoard )( JNIEnv* aEnv, jclass, jlong aDoc, jint aSheet )
{
    kp_sch_doc* doc = ptr<kp_sch_doc>( aDoc );
    char        error[1024] = "";
    kp_board*   b = doc ? kp_sch_doc_board( doc, aSheet, error, sizeof( error ) ) : nullptr;
    return wrap( aEnv, b, error, "The sheet could not be opened." );
}


JNI_FN( jboolean, schDocIsCurrent )( JNIEnv*, jclass, jlong aDoc, jlong aBoard )
{
    const kp_sch_doc* doc = ptr<kp_sch_doc>( aDoc );
    const kp_board*   b = boardPtr( aBoard );
    return doc && b && kp_sch_doc_board_current( doc, b ) != 0 ? JNI_TRUE : JNI_FALSE;
}


JNI_FN( jobjectArray, schDocFileNames )( JNIEnv* aEnv, jclass, jlong aDoc )
{
    const kp_sch_doc*        doc = ptr<kp_sch_doc>( aDoc );
    std::vector<std::string> out;

    if( doc )
    {
        const int32_t count = kp_sch_doc_file_count( doc );
        out.reserve( static_cast<size_t>( std::max( count, 0 ) ) );

        for( int32_t i = 0; i < count; i++ )
        {
            const char* name = kp_sch_doc_file_name( doc, i );
            out.emplace_back( name ? name : "" );
        }
    }

    return toJStringArray( aEnv, out );
}


JNI_FN( jbyteArray, schDocFileText )( JNIEnv* aEnv, jclass, jlong aDoc, jint aFile )
{
    kp_sch_doc* doc = ptr<kp_sch_doc>( aDoc );

    if( !doc )
        return toJByteArray( aEnv, nullptr, 0 );

    size_t      len = 0;
    const char* text = kp_sch_doc_file_text( doc, aFile, &len );
    return toJByteArray( aEnv, text, text ? len : 0 );
}


JNI_FN( jboolean, schDocFileModified )( JNIEnv*, jclass, jlong aDoc, jint aFile )
{
    const kp_sch_doc* doc = ptr<kp_sch_doc>( aDoc );
    return doc && kp_sch_doc_file_modified( doc, aFile ) != 0 ? JNI_TRUE : JNI_FALSE;
}


/** Bitmask: 1 = modified, 2 = canUndo, 4 = canRedo. */
JNI_FN( jint, schDocFlags )( JNIEnv*, jclass, jlong aDoc )
{
    const kp_sch_doc* doc = ptr<kp_sch_doc>( aDoc );

    if( !doc )
        return 0;

    int32_t flags = 0;

    if( kp_sch_doc_modified( doc ) != 0 )
        flags |= 1;

    if( kp_sch_doc_can_undo( doc ) != 0 )
        flags |= 2;

    if( kp_sch_doc_can_redo( doc ) != 0 )
        flags |= 4;

    return flags;
}


/** 2 strings: undo label, redo label. */
JNI_FN( jobjectArray, schDocLabels )( JNIEnv* aEnv, jclass, jlong aDoc )
{
    kp_sch_doc*              doc = ptr<kp_sch_doc>( aDoc );
    std::vector<std::string> out( 2 );

    if( doc )
    {
        // Both labels come back in the same scratch buffer: copy each one before asking for the other
        const char* u = kp_sch_doc_undo_label( doc );
        out[0] = u ? u : "";
        const char* r = kp_sch_doc_redo_label( doc );
        out[1] = r ? r : "";
    }

    return toJStringArray( aEnv, out );
}


JNI_FN( void, schDocMarkSaved )( JNIEnv*, jclass, jlong aDoc, jint aFile )
{
    if( auto* doc = ptr<kp_sch_doc>( aDoc ) )
        kp_sch_doc_mark_saved( doc, aFile );
}


JNI_FN( void, schDocMarkUnsaved )( JNIEnv*, jclass, jlong aDoc, jint aFile )
{
    if( auto* doc = ptr<kp_sch_doc>( aDoc ) )
        kp_sch_doc_mark_unsaved( doc, aFile );
}


JNI_FN( jboolean, schDocUndo )( JNIEnv*, jclass, jlong aDoc )
{
    kp_sch_doc* doc = ptr<kp_sch_doc>( aDoc );
    return doc && kp_sch_doc_undo( doc ) != 0 ? JNI_TRUE : JNI_FALSE;
}


JNI_FN( jboolean, schDocRedo )( JNIEnv*, jclass, jlong aDoc )
{
    kp_sch_doc* doc = ptr<kp_sch_doc>( aDoc );
    return doc && kp_sch_doc_redo( doc ) != 0 ? JNI_TRUE : JNI_FALSE;
}


JNI_FN( void, schEditMove )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jintArray aItems, jdouble aDx, jdouble aDy,
                             jboolean aDrag )
{
    kp_sch_doc*                doc = ptr<kp_sch_doc>( aDoc );
    const kp_board*            b = boardPtr( aBoard );
    const std::vector<kp_item> items = readItems( aEnv, aItems );

    edit( aEnv,
          [&]( char* aErr, size_t aSize )
          {
              return doc && b ? kp_sch_edit_move( doc, b, items.data(), static_cast<int32_t>( items.size() ), aDx, aDy,
                                                  aDrag ? 1 : 0, aErr, aSize )
                              : 0;
          } );
}


JNI_FN( void, schEditRotate )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jintArray aItem )
{
    kp_sch_doc*     doc = ptr<kp_sch_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );
    kp_item         item = {};
    const bool      hasItem = readItem( aEnv, aItem, item );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b && hasItem ? kp_sch_edit_rotate( doc, b, &item, aErr, aSize ) : 0; } );
}


JNI_FN( void, schEditMirror )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jintArray aItem, jboolean aMirrorX )
{
    kp_sch_doc*     doc = ptr<kp_sch_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );
    kp_item         item = {};
    const bool      hasItem = readItem( aEnv, aItem, item );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b && hasItem ? kp_sch_edit_mirror( doc, b, &item, aMirrorX ? 1 : 0, aErr, aSize ) : 0; } );
}


JNI_FN( void, schEditDelete )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jintArray aItems )
{
    kp_sch_doc*                doc = ptr<kp_sch_doc>( aDoc );
    const kp_board*            b = boardPtr( aBoard );
    const std::vector<kp_item> items = readItems( aEnv, aItems );

    edit( aEnv,
          [&]( char* aErr, size_t aSize )
          {
              return doc && b ? kp_sch_edit_delete( doc, b, items.data(), static_cast<int32_t>( items.size() ), aErr,
                                                    aSize )
                              : 0;
          } );
}


JNI_FN( void, schEditSetField )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jint aSymbol, jstring aName,
                                 jstring aValue )
{
    kp_sch_doc*       doc = ptr<kp_sch_doc>( aDoc );
    const kp_board*   b = boardPtr( aBoard );
    const std::string name = fromJString( aEnv, aName );
    const std::string value = fromJString( aEnv, aValue );

    edit( aEnv,
          [&]( char* aErr, size_t aSize )
          {
              return doc && b ? kp_sch_edit_set_field( doc, b, aSymbol, name.c_str(), value.c_str(), aErr, aSize ) : 0;
          } );
}


JNI_FN( void, schEditSetLabelText )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jint aLabel, jstring aText )
{
    kp_sch_doc*       doc = ptr<kp_sch_doc>( aDoc );
    const kp_board*   b = boardPtr( aBoard );
    const std::string text = fromJString( aEnv, aText );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b ? kp_sch_edit_set_label_text( doc, b, aLabel, text.c_str(), aErr, aSize ) : 0; } );
}


JNI_FN( void, schEditAddWire )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jdoubleArray aXy )
{
    kp_sch_doc*               doc = ptr<kp_sch_doc>( aDoc );
    const kp_board*           b = boardPtr( aBoard );
    const std::vector<double> xy = fromJDoubleArray( aEnv, aXy );
    const int32_t             points = static_cast<int32_t>( xy.size() / 2 );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b ? kp_sch_edit_add_wire( doc, b, xy.data(), points, aErr, aSize ) : 0; } );
}


JNI_FN( void, schEditAddLabel )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jdouble aX, jdouble aY, jstring aText,
                                 jint aKind, jint aAngle )
{
    kp_sch_doc*       doc = ptr<kp_sch_doc>( aDoc );
    const kp_board*   b = boardPtr( aBoard );
    const std::string text = fromJString( aEnv, aText );

    edit( aEnv,
          [&]( char* aErr, size_t aSize )
          {
              return doc && b ? kp_sch_edit_add_label( doc, b, aX, aY, text.c_str(), aKind, aAngle, aErr, aSize ) : 0;
          } );
}


// ---- Page settings -----------------------------------------------------------------------

JNI_FN( jobjectArray, paperNames )( JNIEnv* aEnv, jclass )
{
    std::vector<std::string> names;

    while( const char* name = kp_paper_name( static_cast<int32_t>( names.size() ) ) )
        names.emplace_back( name );

    return toJStringArray( aEnv, names );
}


JNI_FN( jdoubleArray, paperSize )( JNIEnv* aEnv, jclass, jstring aName )
{
    double size[2] = {};

    if( !kp_paper_size( fromJString( aEnv, aName ).c_str(), &size[0], &size[1] ) )
        return nullptr;

    jdoubleArray out = aEnv->NewDoubleArray( 2 );

    if( out )
        aEnv->SetDoubleArrayRegion( out, 0, 2, size );

    return out;
}


JNI_FN( jobjectArray, pageTexts )( JNIEnv* aEnv, jclass, jlong aBoard )
{
    const kp_board*          b = boardPtr( aBoard );
    std::vector<std::string> texts;

    for( int32_t i = 0; i < KP_PAGE_TEXT_COUNT; ++i )
        texts.emplace_back( kp_board_page_text( b, i ) );

    return toJStringArray( aEnv, texts );
}


JNI_FN( jdoubleArray, pageSize )( JNIEnv* aEnv, jclass, jlong aBoard )
{
    double size[2] = {};
    kp_board_page_size( boardPtr( aBoard ), &size[0], &size[1] );
    jdoubleArray out = aEnv->NewDoubleArray( 2 );

    if( out )
        aEnv->SetDoubleArrayRegion( out, 0, 2, size );

    return out;
}


JNI_FN( jobjectArray, drawingSheet )( JNIEnv* aEnv, jclass, jlong aBoard )
{
    const kp_board* b = boardPtr( aBoard );
    return toJStringArray( aEnv, { kp_board_drawing_sheet( b ), kp_board_drawing_sheet_note( b ) } );
}


JNI_FN( void, setProject )( JNIEnv* aEnv, jclass, jlong aBoard, jobjectArray aNames, jobjectArray aDatas, jstring aName )
{
    FileSet files( aEnv, aNames, aDatas );

    if( kp_board* b = boardPtr( aBoard ) )
        kp_board_set_project( b, files.get(), fromJString( aEnv, aName ).c_str() );
}


/// The texts of a page as the core takes them.
struct PageTexts
{
    std::vector<std::string> strings;
    std::vector<const char*> pointers = std::vector<const char*>( KP_PAGE_TEXT_COUNT );

    PageTexts( JNIEnv* aEnv, jobjectArray aTexts ) : strings( fromJStringArray( aEnv, aTexts ) )
    {
        for( size_t i = 0; i < pointers.size() && i < strings.size(); ++i )
            pointers[i] = strings[i].c_str();
    }
};


JNI_FN( void, editSetPage )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jobjectArray aTexts, jdouble aWidth,
                             jdouble aHeight )
{
    kp_doc*         doc = ptr<kp_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );
    const PageTexts texts( aEnv, aTexts );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b ? kp_edit_set_page( doc, b, texts.pointers.data(), aWidth, aHeight, aErr, aSize ) : 0; } );
}


JNI_FN( void, schEditSetPage )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jobjectArray aTexts, jdouble aWidth,
                                jdouble aHeight, jboolean aEverySheet )
{
    kp_sch_doc*     doc = ptr<kp_sch_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );
    const PageTexts texts( aEnv, aTexts );

    edit( aEnv,
          [&]( char* aErr, size_t aSize )
          {
              return doc && b ? kp_sch_edit_set_page( doc, b, texts.pointers.data(), aWidth, aHeight, aEverySheet ? 1 : 0, aErr,
                                                      aSize )
                              : 0;
          } );
}


JNI_FN( void, schEditAddBus )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jdoubleArray aXy )
{
    kp_sch_doc*               doc = ptr<kp_sch_doc>( aDoc );
    const kp_board*           b = boardPtr( aBoard );
    const std::vector<double> xy = fromJDoubleArray( aEnv, aXy );
    const int32_t             points = static_cast<int32_t>( xy.size() / 2 );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b ? kp_sch_edit_add_bus( doc, b, xy.data(), points, aErr, aSize ) : 0; } );
}


JNI_FN( jobjectArray, schBusNets )( JNIEnv* aEnv, jclass, jlong aBoard, jint aLine )
{
    const kp_board* b = boardPtr( aBoard );
    const int32_t   count = b ? kp_sch_bus_net_count( b, aLine ) : -1;

    if( count < 0 )
        return nullptr;

    std::vector<std::string> names;

    for( int32_t i = 0; i < count; ++i )
        names.emplace_back( kp_sch_bus_net( b, aLine, i ) );

    return toJStringArray( aEnv, names );
}


JNI_FN( void, schEditUnfoldBus )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jint aLine, jdouble aX, jdouble aY,
                                  jstring aNets, jint aSideX, jint aSideY )
{
    kp_sch_doc*       doc = ptr<kp_sch_doc>( aDoc );
    const kp_board*   b = boardPtr( aBoard );
    const std::string nets = fromJString( aEnv, aNets );

    edit( aEnv,
          [&]( char* aErr, size_t aSize )
          {
              return doc && b ? kp_sch_edit_unfold_bus( doc, b, aLine, aX, aY, nets.c_str(), aSideX, aSideY, aErr, aSize )
                              : 0;
          } );
}


JNI_FN( void, schEditAddSheet )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jdouble aX, jdouble aY, jdouble aWidth,
                                 jdouble aHeight, jstring aName, jstring aFile )
{
    kp_sch_doc*       doc = ptr<kp_sch_doc>( aDoc );
    const kp_board*   b = boardPtr( aBoard );
    const std::string name = fromJString( aEnv, aName );
    const std::string file = fromJString( aEnv, aFile );

    edit( aEnv,
          [&]( char* aErr, size_t aSize )
          {
              return doc && b ? kp_sch_edit_add_sheet( doc, b, aX, aY, aWidth, aHeight, name.c_str(), file.c_str(), aErr,
                                                       aSize )
                              : 0;
          } );
}


JNI_FN( void, schEditSetSheetName )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jint aSheet, jstring aName )
{
    kp_sch_doc*       doc = ptr<kp_sch_doc>( aDoc );
    const kp_board*   b = boardPtr( aBoard );
    const std::string name = fromJString( aEnv, aName );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b ? kp_sch_edit_set_sheet_name( doc, b, aSheet, name.c_str(), aErr, aSize ) : 0; } );
}


JNI_FN( jint, schSheetMissingPins )( JNIEnv*, jclass, jlong aBoard, jint aSheet )
{
    const kp_board* b = boardPtr( aBoard );
    return b ? kp_sch_sheet_missing_pins( b, aSheet ) : 0;
}


JNI_FN( jint, schEditImportSheetPins )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jint aSheet )
{
    kp_sch_doc*     doc = ptr<kp_sch_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );
    int32_t         added = 0;

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b ? kp_sch_edit_import_sheet_pins( doc, b, aSheet, &added, aErr, aSize ) : 0; } );
    return added;
}


JNI_FN( jstring, schLabelText )( JNIEnv* aEnv, jclass, jlong aBoard, jint aLabel )
{
    const kp_board* b = boardPtr( aBoard );
    return toJString( aEnv, b ? kp_sch_label_text( b, aLabel ) : "" );
}


JNI_FN( jint, schLabelShape )( JNIEnv*, jclass, jlong aBoard, jint aLabel )
{
    const kp_board* b = boardPtr( aBoard );
    return b ? kp_sch_label_shape( b, aLabel ) : -1;
}


JNI_FN( void, schEditSetLabelShape )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jint aLabel, jint aShape )
{
    kp_sch_doc*     doc = ptr<kp_sch_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b ? kp_sch_edit_set_label_shape( doc, b, aLabel, aShape, aErr, aSize ) : 0; } );
}


/** Places a library symbol; returns the reference it got. */
JNI_FN( jstring, schEditAddSymbol )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jstring aLibrary, jbyteArray aSymbol,
                                     jint aUnit, jdouble aX, jdouble aY, jint aAngle, jstring aReference )
{
    kp_sch_doc*       doc = ptr<kp_sch_doc>( aDoc );
    const kp_board*   b = boardPtr( aBoard );
    const std::string library = fromJString( aEnv, aLibrary );
    const std::string reference = fromJString( aEnv, aReference );
    ByteView          symbol( aEnv, aSymbol );
    char              placed[128] = "";

    edit( aEnv,
          [&]( char* aErr, size_t aSize )
          {
              return doc && b ? kp_sch_edit_add_symbol( doc, b, library.c_str(), symbol.data(), symbol.size(), aUnit, aX,
                                                        aY, 1, aAngle, reference.c_str(), placed, sizeof( placed ), aErr,
                                                        aSize )
                              : 0;
          } );
    return toJString( aEnv, placed );
}


JNI_FN( void, schEditAddNoConnect )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jdouble aX, jdouble aY )
{
    kp_sch_doc*     doc = ptr<kp_sch_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b ? kp_sch_edit_add_no_connect( doc, b, aX, aY, aErr, aSize ) : 0; } );
}


JNI_FN( void, schEditAddJunction )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jdouble aX, jdouble aY )
{
    kp_sch_doc*     doc = ptr<kp_sch_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return doc && b ? kp_sch_edit_add_junction( doc, b, aX, aY, aErr, aSize ) : 0; } );
}


/** Bulk-annotates all sheets of the schematic; returns how many references changed. */
JNI_FN( jint, schEditAnnotate )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jint aOrder, jboolean aReset )
{
    kp_sch_doc*     doc = ptr<kp_sch_doc>( aDoc );
    const kp_board* b = boardPtr( aBoard );
    int32_t         changed = 0;

    edit( aEnv,
          [&]( char* aErr, size_t aSize )
          {
              return doc && b ? kp_sch_edit_annotate( doc, b, aOrder, aReset ? 1 : 0, &changed, aErr, aSize ) : 0;
          } );
    return static_cast<jint>( changed );
}


/**
 * Preview of an orthogonal schematic wire from a stroke:
 * empty when no wire is produced, else [startKind, endKind, x0, y0, ...].
 */
JNI_FN( jdoubleArray, schEditRoute )( JNIEnv* aEnv, jclass, jlong aBoard, jdoubleArray aXy, jdouble aGrid,
                                      jdouble aSnapRadius )
{
    const kp_board*           b = boardPtr( aBoard );
    const std::vector<double> xy = fromJDoubleArray( aEnv, aXy );
    const int32_t             points = static_cast<int32_t>( xy.size() / 2 );

    if( !b || points < 2 )
        return toJDoubleArray( aEnv, nullptr, 0 );

    double        outXy[8] = {};
    int32_t       startKind = 0, endKind = 0;
    const int32_t n = kp_sch_edit_route( b, xy.data(), points, aGrid, aSnapRadius, outXy, 4, &startKind, &endKind );

    if( n <= 0 )
        return toJDoubleArray( aEnv, nullptr, 0 );

    const int32_t       clamped = std::min( n, 4 );
    std::vector<double> out;
    out.reserve( 2 + static_cast<size_t>( clamped ) * 2 );
    out.push_back( static_cast<double>( startKind ) );
    out.push_back( static_cast<double>( endKind ) );

    for( int32_t i = 0; i < clamped * 2; i++ )
        out.push_back( outXy[i] );

    return toJDoubleArray( aEnv, out );
}


/** Snaps a schematic tap to a nearby connection point or grid: [kind, x, y], or null if not a schematic. */
JNI_FN( jdoubleArray, schSnap )( JNIEnv* aEnv, jclass, jlong aBoard, jdouble aX, jdouble aY, jdouble aGrid,
                                 jdouble aSnapRadius )
{
    const kp_board* b = boardPtr( aBoard );

    if( !b )
        return nullptr;

    double        outX = 0.0;
    double        outY = 0.0;
    const int32_t kind = kp_sch_snap( b, aX, aY, aGrid, aSnapRadius, &outX, &outY );

    if( kind < 0 )
        return nullptr;

    const double out[3] = { static_cast<double>( kind ), outX, outY };
    return toJDoubleArray( aEnv, out, 3 );
}


// ---- Update PCB from schematic (kp_pcb_update) -------------------------------------------

JNI_FN( jlong, updatePlan )( JNIEnv*, jclass, jlong aSchematic, jlong aBoard )
{
    const kp_board* sch = boardPtr( aSchematic );
    const kp_board* brd = boardPtr( aBoard );

    if( !sch || !brd )
        return 0;

    return handle( kp_sch_pcb_plan( sch, brd ) );
}


JNI_FN( void, updateFree )( JNIEnv*, jclass, jlong aUpdate )
{
    if( auto* u = ptr<kp_pcb_update>( aUpdate ) )
        kp_pcb_update_free( u );
}


/**
 * All 26 fields of kp_pcb_update_counts in declaration order:
 * 0 symbols, 1 footprints, 2 matched_by_path, 3 matched_by_reference, 4 reference_changes,
 * 5 value_changes, 6 association_changes, 7 footprint_differs, 8 pads_connected,
 * 9 pads_reconnected, 10 pads_disconnected, 11 nets_added, 12 nets_renamed, 13 nets_removed,
 * 14 missing_footprints, 15 extra_footprints, 16 nets_with_items_left, 17 warnings,
 * 18 changes, 19 incomplete, 20 items_reconnected, 21 zones_reconnected, 22 field_updates,
 * 23 attribute_changes, 24 pin_updates, 25 footprints_added.
 */
JNI_FN( jintArray, updateCounts )( JNIEnv* aEnv, jclass, jlong aUpdate )
{
    const kp_pcb_update* u = ptr<kp_pcb_update>( aUpdate );
    kp_pcb_update_counts c = {};

    if( u )
        kp_pcb_update_get_counts( u, &c );

    const int32_t out[26] = {
        c.symbols,           c.footprints,        c.matched_by_path,    c.matched_by_reference,
        c.reference_changes, c.value_changes,     c.association_changes, c.footprint_differs,
        c.pads_connected,    c.pads_reconnected,  c.pads_disconnected,  c.nets_added,
        c.nets_renamed,      c.nets_removed,      c.missing_footprints, c.extra_footprints,
        c.nets_with_items_left, c.warnings,       c.changes,            c.incomplete,
        c.items_reconnected, c.zones_reconnected, c.field_updates,      c.attribute_changes,
        c.pin_updates,       c.footprints_added
    };

    return toJIntArray( aEnv, out, 26 );
}


/** 3 ints per update line: kind, severity, footprint. */
JNI_FN( jintArray, updateLines )( JNIEnv* aEnv, jclass, jlong aUpdate )
{
    const kp_pcb_update* u = ptr<kp_pcb_update>( aUpdate );
    std::vector<int32_t> out;

    if( u )
    {
        const int32_t count = kp_pcb_update_count( u );
        out.reserve( static_cast<size_t>( std::max( count, 0 ) ) * 3 );

        for( int32_t i = 0; i < count; i++ )
        {
            kp_pcb_update_line line = {};
            kp_pcb_update_get( u, i, &line );
            out.push_back( line.kind );
            out.push_back( line.severity );
            out.push_back( line.footprint );
        }
    }

    return toJIntArray( aEnv, out );
}


JNI_FN( jobjectArray, updateTexts )( JNIEnv* aEnv, jclass, jlong aUpdate )
{
    const kp_pcb_update*     u = ptr<kp_pcb_update>( aUpdate );
    std::vector<std::string> out;

    if( u )
    {
        const int32_t count = kp_pcb_update_count( u );
        out.reserve( static_cast<size_t>( std::max( count, 0 ) ) );

        for( int32_t i = 0; i < count; i++ )
        {
            const char* text = kp_pcb_update_text( u, i );
            out.emplace_back( text ? text : "" );
        }
    }

    return toJStringArray( aEnv, out );
}


JNI_FN( jobjectArray, updateLibraryIds )( JNIEnv* aEnv, jclass, jlong aUpdate )
{
    const kp_pcb_update*     u = ptr<kp_pcb_update>( aUpdate );
    std::vector<std::string> out;

    if( u )
    {
        const int32_t count = kp_pcb_update_library_count( u );
        out.reserve( static_cast<size_t>( std::max( count, 0 ) ) );

        for( int32_t i = 0; i < count; i++ )
        {
            const char* id = kp_pcb_update_library_id( u, i );
            out.emplace_back( id ? id : "" );
        }
    }

    return toJStringArray( aEnv, out );
}


JNI_FN( void, updateSetFootprint )( JNIEnv* aEnv, jclass, jlong aUpdate, jlong aBoard, jstring aFpid,
                                    jbyteArray aLibBytes )
{
    kp_pcb_update*  u = ptr<kp_pcb_update>( aUpdate );
    const kp_board* b = boardPtr( aBoard );

    if( !u || !b )
        return;

    const std::string fpid = fromJString( aEnv, aFpid );
    ByteView          lib( aEnv, aLibBytes );

    if( !lib.empty() )
        kp_pcb_update_set_footprint( u, b, fpid.c_str(), lib.data(), lib.size() );
}
