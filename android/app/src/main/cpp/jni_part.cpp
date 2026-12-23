/*
 * Netloom - PCB design for Android
 * Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
 *
 * JNI bindings for the footprint and symbol editor (kp_part_*) and the symbols of a library file
 * (kp_symlib_*). Items cross as five numbers each (type, index, footprint, net, layer), JSON lists
 * as UTF-8 bytes.
 */
#include "jni_util.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

using namespace jni;

namespace
{

jbyteArray bytesOf( JNIEnv* aEnv, const char* aText )
{
    return toJByteArray( aEnv, aText, aText ? std::strlen( aText ) : 0 );
}

/** A Java string that may be null, for C functions where NULL means something. */
class OptionalString
{
public:
    OptionalString( JNIEnv* aEnv, jstring aString ) :
            m_null( aString == nullptr ),
            m_text( fromJString( aEnv, aString ) )
    {
    }

    const char* get() const { return m_null ? nullptr : m_text.c_str(); }

private:
    bool        m_null;
    std::string m_text;
};

}


JNI_FN( jlong, partOpen )( JNIEnv* aEnv, jclass, jint aKind, jbyteArray aText, jstring aName )
{
    ByteView             text( aEnv, aText );
    const OptionalString name( aEnv, aName );
    char                 error[1024] = "";
    kp_part*             part = kp_part_open( aKind, text.data(), text.size(), name.get(), error, sizeof( error ) );

    if( !part )
        throwNetloom( aEnv, error[0] ? error : "The file could not be opened." );

    return handle( part );
}


JNI_FN( jlong, partNew )( JNIEnv* aEnv, jclass, jint aKind, jstring aName )
{
    const std::string name = fromJString( aEnv, aName );
    char              error[1024] = "";
    kp_part*          part = kp_part_new( aKind, name.c_str(), error, sizeof( error ) );

    if( !part )
        throwNetloom( aEnv, error[0] ? error : "The part could not be made." );

    return handle( part );
}


JNI_FN( void, partFree )( JNIEnv*, jclass, jlong aPart )
{
    if( auto* part = ptr<kp_part>( aPart ) )
        kp_part_free( part );
}


JNI_FN( jstring, partName )( JNIEnv* aEnv, jclass, jlong aPart )
{
    auto*       part = ptr<kp_part>( aPart );
    const char* name = part ? kp_part_name( part ) : nullptr;
    return toJString( aEnv, name ? name : "" );
}


JNI_FN( jbyteArray, partText )( JNIEnv* aEnv, jclass, jlong aPart )
{
    auto*       part = ptr<kp_part>( aPart );
    size_t      length = 0;
    const char* text = part ? kp_part_text( part, &length ) : nullptr;
    return toJByteArray( aEnv, text, text ? length : 0 );
}


JNI_FN( jboolean, partModified )( JNIEnv*, jclass, jlong aPart )
{
    const auto* part = ptr<kp_part>( aPart );
    return part && kp_part_modified( part ) != 0;
}


JNI_FN( void, partMarkSaved )( JNIEnv*, jclass, jlong aPart )
{
    if( auto* part = ptr<kp_part>( aPart ) )
        kp_part_mark_saved( part );
}


JNI_FN( void, partMarkUnsaved )( JNIEnv*, jclass, jlong aPart )
{
    if( auto* part = ptr<kp_part>( aPart ) )
        kp_part_mark_unsaved( part );
}


JNI_FN( jboolean, partUndo )( JNIEnv*, jclass, jlong aPart )
{
    auto* part = ptr<kp_part>( aPart );
    return part && kp_part_undo( part ) != 0;
}


JNI_FN( jboolean, partRedo )( JNIEnv*, jclass, jlong aPart )
{
    auto* part = ptr<kp_part>( aPart );
    return part && kp_part_redo( part ) != 0;
}


/** What undo would take back, null if there is nothing. */
JNI_FN( jstring, partUndoLabel )( JNIEnv* aEnv, jclass, jlong aPart )
{
    auto*       part = ptr<kp_part>( aPart );
    const char* label = part ? kp_part_undo_label( part ) : nullptr;
    return label ? toJString( aEnv, label ) : nullptr;
}


JNI_FN( jstring, partRedoLabel )( JNIEnv* aEnv, jclass, jlong aPart )
{
    auto*       part = ptr<kp_part>( aPart );
    const char* label = part ? kp_part_redo_label( part ) : nullptr;
    return label ? toJString( aEnv, label ) : nullptr;
}


/** Units, body styles, the unit and the body style shown. */
JNI_FN( jintArray, partView )( JNIEnv* aEnv, jclass, jlong aPart )
{
    auto*   part = ptr<kp_part>( aPart );
    int32_t view[4] = { 1, 1, 1, 1 };

    if( part )
    {
        view[0] = kp_part_unit_count( part );
        view[1] = kp_part_body_style_count( part );
        view[2] = kp_part_unit( part );
        view[3] = kp_part_body_style( part );
    }

    return toJIntArray( aEnv, view, 4 );
}


JNI_FN( void, partSetView )( JNIEnv*, jclass, jlong aPart, jint aUnit, jint aBodyStyle )
{
    if( auto* part = ptr<kp_part>( aPart ) )
        kp_part_set_view( part, aUnit, aBodyStyle );
}


/** The part as a board handle (freeBoard), with a grid of aGrid mm (0 = none). */
JNI_FN( jlong, partBoard )( JNIEnv* aEnv, jclass, jlong aPart, jdouble aGrid )
{
    auto*     part = ptr<kp_part>( aPart );
    char      error[1024] = "";
    kp_board* board = part ? kp_part_board( part, aGrid, error, sizeof( error ) ) : nullptr;
    return wrap( aEnv, board, error );
}


JNI_FN( jboolean, partHas )( JNIEnv*, jclass, jlong aPart, jint aType, jint aIndex )
{
    auto* part = ptr<kp_part>( aPart );
    return part && kp_part_has( part, aType, aIndex ) != 0;
}


JNI_FN( jbyteArray, partEntriesJson )( JNIEnv* aEnv, jclass, jlong aPart )
{
    auto* part = ptr<kp_part>( aPart );
    return bytesOf( aEnv, part ? kp_part_entries_json( part ) : nullptr );
}


JNI_FN( jbyteArray, partCheckJson )( JNIEnv* aEnv, jclass, jlong aPart )
{
    auto* part = ptr<kp_part>( aPart );
    return bytesOf( aEnv, part ? kp_part_check_json( part ) : nullptr );
}


JNI_FN( jbyteArray, partFieldsJson )( JNIEnv* aEnv, jclass, jlong aPart, jintArray aItems )
{
    auto*                      part = ptr<kp_part>( aPart );
    const std::vector<kp_item> items = readItems( aEnv, aItems );
    return bytesOf( aEnv, part ? kp_part_fields_json( part, items.data(), static_cast<int32_t>( items.size() ) )
                               : nullptr );
}


/** 1 = done, 2 = done and the items have new numbers. */
JNI_FN( jint, partSet )( JNIEnv* aEnv, jclass, jlong aPart, jintArray aItems, jstring aKey, jstring aValue )
{
    auto*                      part = ptr<kp_part>( aPart );
    const std::vector<kp_item> items = readItems( aEnv, aItems );
    const std::string          key = fromJString( aEnv, aKey );
    const std::string          value = fromJString( aEnv, aValue );
    int32_t                    result = 0;

    edit( aEnv,
          [&]( char* aError, size_t aSize )
          {
              result = part ? kp_part_set( part, items.data(), static_cast<int32_t>( items.size() ), key.c_str(),
                                           value.c_str(), aError, aSize )
                            : 0;
              return result;
          } );

    return result;
}


JNI_FN( void, partMove )( JNIEnv* aEnv, jclass, jlong aPart, jintArray aItems, jdouble aDx, jdouble aDy )
{
    auto*                      part = ptr<kp_part>( aPart );
    const std::vector<kp_item> items = readItems( aEnv, aItems );

    edit( aEnv,
          [&]( char* aError, size_t aSize )
          {
              return part ? kp_part_move( part, items.data(), static_cast<int32_t>( items.size() ), aDx, aDy, aError,
                                          aSize )
                          : 0;
          } );
}


JNI_FN( void, partRotate )( JNIEnv* aEnv, jclass, jlong aPart, jintArray aItems, jdouble aX, jdouble aY,
                            jint aDegrees )
{
    auto*                      part = ptr<kp_part>( aPart );
    const std::vector<kp_item> items = readItems( aEnv, aItems );

    edit( aEnv,
          [&]( char* aError, size_t aSize )
          {
              return part ? kp_part_rotate( part, items.data(), static_cast<int32_t>( items.size() ), aX, aY, aDegrees,
                                            aError, aSize )
                          : 0;
          } );
}


JNI_FN( void, partMirror )( JNIEnv* aEnv, jclass, jlong aPart, jintArray aItems, jdouble aX, jdouble aY,
                            jboolean aLeftRight )
{
    auto*                      part = ptr<kp_part>( aPart );
    const std::vector<kp_item> items = readItems( aEnv, aItems );

    edit( aEnv,
          [&]( char* aError, size_t aSize )
          {
              return part ? kp_part_mirror( part, items.data(), static_cast<int32_t>( items.size() ), aX, aY,
                                            aLeftRight ? 1 : 0, aError, aSize )
                          : 0;
          } );
}


JNI_FN( void, partDelete )( JNIEnv* aEnv, jclass, jlong aPart, jintArray aItems )
{
    auto*                      part = ptr<kp_part>( aPart );
    const std::vector<kp_item> items = readItems( aEnv, aItems );

    edit( aEnv,
          [&]( char* aError, size_t aSize )
          {
              return part ? kp_part_delete( part, items.data(), static_cast<int32_t>( items.size() ), aError, aSize )
                          : 0;
          } );
}


/** Copies in columns x rows; the new items. */
JNI_FN( jintArray, partDuplicate )( JNIEnv* aEnv, jclass, jlong aPart, jintArray aItems, jint aColumns, jint aRows,
                                    jdouble aDx, jdouble aDy )
{
    auto*                      part = ptr<kp_part>( aPart );
    const std::vector<kp_item> items = readItems( aEnv, aItems );
    std::vector<kp_item>       out( 10000 );
    int32_t                    made = 0;

    edit( aEnv,
          [&]( char* aError, size_t aSize )
          {
              made = part ? kp_part_duplicate( part, items.data(), static_cast<int32_t>( items.size() ), aColumns, aRows,
                                               aDx, aDy, out.data(), static_cast<int32_t>( out.size() ), aError, aSize )
                          : 0;
              return made;
          } );

    const size_t count = made > 0 ? std::min( static_cast<size_t>( made ), out.size() ) : 0;
    return writeItems( aEnv, out.data(), count );
}


/** aXY: the points of the new item. aText null: the next number, or the default layer. */
JNI_FN( jintArray, partAdd )( JNIEnv* aEnv, jclass, jlong aPart, jstring aWhat, jdoubleArray aXY, jstring aText )
{
    auto*                     part = ptr<kp_part>( aPart );
    const std::string         what = fromJString( aEnv, aWhat );
    const std::vector<double> xy = fromJDoubleArray( aEnv, aXY );
    const OptionalString      text( aEnv, aText );
    kp_item                   out = {};

    edit( aEnv,
          [&]( char* aError, size_t aSize )
          {
              return part ? kp_part_add( part, what.c_str(), xy.data(), static_cast<int32_t>( xy.size() / 2 ),
                                         text.get(), &out, aError, aSize )
                          : 0;
          } );

    return writeItems( aEnv, &out, 1 );
}


/** The movement (dx, dy) changed so that the first item ends on the grid. */
JNI_FN( jdoubleArray, partSnap )( JNIEnv* aEnv, jclass, jlong aPart, jintArray aItems, jdouble aGrid, jdouble aDx,
                                  jdouble aDy )
{
    auto*                      part = ptr<kp_part>( aPart );
    const std::vector<kp_item> items = readItems( aEnv, aItems );
    double                     by[2] = { aDx, aDy };

    if( part )
        kp_part_snap( part, items.data(), static_cast<int32_t>( items.size() ), aGrid, &by[0], &by[1] );

    return toJDoubleArray( aEnv, by, 2 );
}


/** The point a selection turns about. */
JNI_FN( jdoubleArray, partCentre )( JNIEnv* aEnv, jclass, jlong aPart, jintArray aItems, jdouble aGrid )
{
    auto*                      part = ptr<kp_part>( aPart );
    const std::vector<kp_item> items = readItems( aEnv, aItems );
    double                     at[2] = { 0, 0 };

    if( part )
        kp_part_centre( part, items.data(), static_cast<int32_t>( items.size() ), aGrid, &at[0], &at[1] );

    return toJDoubleArray( aEnv, at, 2 );
}


/** The names of the symbols of a .kicad_sym file. */
JNI_FN( jobjectArray, symlibNames )( JNIEnv* aEnv, jclass, jbyteArray aText )
{
    ByteView                 text( aEnv, aText );
    char                     error[1024] = "";
    std::vector<std::string> names;
    kp_symlib*               library = kp_symlib_open( text.data(), text.size(), error, sizeof( error ) );

    if( !library )
    {
        throwNetloom( aEnv, error[0] ? error : "The file could not be opened." );
        return nullptr;
    }

    for( int32_t i = 0; i < kp_symlib_count( library ); i++ )
        names.emplace_back( kp_symlib_name( library, i ) );

    kp_symlib_free( library );
    return toJStringArray( aEnv, names );
}


JNI_FN( jbyteArray, symlibSymbol )( JNIEnv* aEnv, jclass, jbyteArray aText, jstring aName )
{
    ByteView          text( aEnv, aText );
    const std::string name = fromJString( aEnv, aName );
    kp_symlib*        library = kp_symlib_open( text.data(), text.size(), nullptr, 0 );
    jbyteArray        out = nullptr;

    for( int32_t i = 0; library && i < kp_symlib_count( library ); i++ )
    {
        if( name != kp_symlib_name( library, i ) )
            continue;

        size_t length = 0;

        if( char* one = kp_symlib_symbol( library, i, &length, nullptr, 0 ) )
        {
            out = toJByteArray( aEnv, one, length );
            kp_libpack_text_free( one );
        }

        break;
    }

    if( library )
        kp_symlib_free( library );

    return out;
}
