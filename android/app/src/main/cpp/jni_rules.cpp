/*
 * Netloom - PCB design for Android
 * Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
 *
 * JNI bindings for editing design rules and net classes in .kicad_pro (kp_rules_*).
 */
#include "jni_util.h"

#include <limits>
#include <string>
#include <vector>

using namespace jni;


JNI_FN( jlong, rulesOpen )( JNIEnv* aEnv, jclass, jbyteArray aJson )
{
    ByteView view( aEnv, aJson );
    kp_rules* r = view.empty() ? kp_rules_open( nullptr, 0 ) : kp_rules_open( view.data(), view.size() );
    return handle( r );
}


JNI_FN( void, rulesFree )( JNIEnv*, jclass, jlong aRules )
{
    kp_rules_free( ptr<kp_rules>( aRules ) );
}


JNI_FN( jbyteArray, rulesText )( JNIEnv* aEnv, jclass, jlong aRules )
{
    const kp_rules* r = ptr<kp_rules>( aRules );

    if( !r )
        return toJByteArray( aEnv, "", 0 );

    size_t      len = 0;
    const char* text = kp_rules_text( r, &len );
    return toJByteArray( aEnv, text ? text : "", len );
}


JNI_FN( jdouble, rulesGet )( JNIEnv* aEnv, jclass, jlong aRules, jstring aKey )
{
    const kp_rules* r = ptr<kp_rules>( aRules );

    if( !r )
        return std::numeric_limits<double>::quiet_NaN();

    const std::string key = fromJString( aEnv, aKey );
    return kp_rules_get( r, key.c_str() );
}


/** What KiCad takes for a rule that is not in the file, or NaN. */
JNI_FN( jdouble, rulesDefault )( JNIEnv* aEnv, jclass, jstring aKey )
{
    const std::string key = fromJString( aEnv, aKey );
    return kp_rules_default( key.c_str() );
}


JNI_FN( void, rulesSet )( JNIEnv* aEnv, jclass, jlong aRules, jstring aKey, jdouble aValue )
{
    kp_rules*         r = ptr<kp_rules>( aRules );
    const std::string key = fromJString( aEnv, aKey );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return r ? kp_rules_set( r, key.c_str(), aValue, aErr, aSize ) : 0; } );
}


JNI_FN( jobjectArray, rulesClassNames )( JNIEnv* aEnv, jclass, jlong aRules )
{
    const kp_rules*          r = ptr<kp_rules>( aRules );
    std::vector<std::string> names;

    if( r )
    {
        const int32_t count = kp_rules_class_count( r );
        names.reserve( count > 0 ? static_cast<size_t>( count ) : 0 );

        for( int32_t i = 0; i < count; ++i )
        {
            const char* name = kp_rules_class_name( r, i );
            names.emplace_back( name ? name : "" );
        }
    }

    return toJStringArray( aEnv, names );
}


JNI_FN( jdouble, rulesClassGet )( JNIEnv* aEnv, jclass, jlong aRules, jint aCls, jstring aKey )
{
    const kp_rules* r = ptr<kp_rules>( aRules );

    if( !r )
        return std::numeric_limits<double>::quiet_NaN();

    const std::string key = fromJString( aEnv, aKey );
    return kp_rules_class_get( r, aCls, key.c_str() );
}


JNI_FN( void, rulesClassSet )( JNIEnv* aEnv, jclass, jlong aRules, jint aCls, jstring aKey, jdouble aValue )
{
    kp_rules*         r = ptr<kp_rules>( aRules );
    const std::string key = fromJString( aEnv, aKey );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return r ? kp_rules_class_set( r, aCls, key.c_str(), aValue, aErr, aSize ) : 0; } );
}


JNI_FN( void, rulesClassAdd )( JNIEnv* aEnv, jclass, jlong aRules, jstring aName )
{
    kp_rules*         r = ptr<kp_rules>( aRules );
    const std::string name = fromJString( aEnv, aName );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return r ? kp_rules_class_add( r, name.c_str(), aErr, aSize ) : 0; } );
}


JNI_FN( void, rulesClassRename )( JNIEnv* aEnv, jclass, jlong aRules, jint aCls, jstring aNewName )
{
    kp_rules*         r = ptr<kp_rules>( aRules );
    const std::string newName = fromJString( aEnv, aNewName );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return r ? kp_rules_class_rename( r, aCls, newName.c_str(), aErr, aSize ) : 0; } );
}


JNI_FN( void, rulesClassRemove )( JNIEnv* aEnv, jclass, jlong aRules, jint aCls )
{
    kp_rules* r = ptr<kp_rules>( aRules );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return r ? kp_rules_class_remove( r, aCls, aErr, aSize ) : 0; } );
}


/** Returns alternating `[pattern0, netClass0, pattern1, netClass1, ...]`. */
JNI_FN( jobjectArray, rulesPatterns )( JNIEnv* aEnv, jclass, jlong aRules )
{
    const kp_rules*          r = ptr<kp_rules>( aRules );
    std::vector<std::string> out;

    if( r )
    {
        const int32_t count = kp_rules_pattern_count( r );
        out.reserve( count > 0 ? static_cast<size_t>( count ) * 2 : 0 );

        for( int32_t i = 0; i < count; ++i )
        {
            const char* pattern = nullptr;
            const char* netClass = nullptr;

            if( kp_rules_pattern_get( r, i, &pattern, &netClass ) != 0 )
            {
                out.emplace_back( pattern ? pattern : "" );
                out.emplace_back( netClass ? netClass : "" );
            }
        }
    }

    return toJStringArray( aEnv, out );
}


JNI_FN( void, rulesPatternAdd )( JNIEnv* aEnv, jclass, jlong aRules, jstring aPattern, jstring aNetClass )
{
    kp_rules*         r = ptr<kp_rules>( aRules );
    const std::string pattern = fromJString( aEnv, aPattern );
    const std::string netClass = fromJString( aEnv, aNetClass );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return r ? kp_rules_pattern_add( r, pattern.c_str(), netClass.c_str(), aErr, aSize ) : 0; } );
}


JNI_FN( void, rulesPatternRemove )( JNIEnv* aEnv, jclass, jlong aRules, jint aIndex )
{
    kp_rules* r = ptr<kp_rules>( aRules );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          { return r ? kp_rules_pattern_remove( r, aIndex, aErr, aSize ) : 0; } );
}


JNI_FN( jdoubleArray, rulesTrackWidths )( JNIEnv* aEnv, jclass, jlong aRules )
{
    const kp_rules*     r = ptr<kp_rules>( aRules );
    std::vector<double> widths;

    if( r )
    {
        const int32_t count = kp_rules_track_widths_get( r, nullptr, 0 );

        if( count > 0 )
        {
            widths.resize( static_cast<size_t>( count ) );
            kp_rules_track_widths_get( r, widths.data(), count );
        }
    }

    return toJDoubleArray( aEnv, widths );
}


JNI_FN( void, rulesSetTrackWidths )( JNIEnv* aEnv, jclass, jlong aRules, jdoubleArray aWidths )
{
    kp_rules*                 r = ptr<kp_rules>( aRules );
    const std::vector<double> widths = fromJDoubleArray( aEnv, aWidths );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          {
              return r ? kp_rules_track_widths_set( r, widths.empty() ? nullptr : widths.data(),
                                                    static_cast<int32_t>( widths.size() ), aErr, aSize )
                       : 0;
          } );
}


/** Returns interleaved `[diameter0, drill0, diameter1, drill1, ...]`. */
JNI_FN( jdoubleArray, rulesViaSizes )( JNIEnv* aEnv, jclass, jlong aRules )
{
    const kp_rules*     r = ptr<kp_rules>( aRules );
    std::vector<double> out;

    if( r )
    {
        const int32_t count = kp_rules_via_sizes_get( r, nullptr, nullptr, 0 );

        if( count > 0 )
        {
            std::vector<double> dias( static_cast<size_t>( count ) );
            std::vector<double> drills( static_cast<size_t>( count ) );
            kp_rules_via_sizes_get( r, dias.data(), drills.data(), count );
            out.reserve( static_cast<size_t>( count ) * 2 );

            for( int32_t i = 0; i < count; ++i )
            {
                out.push_back( dias[static_cast<size_t>( i )] );
                out.push_back( drills[static_cast<size_t>( i )] );
            }
        }
    }

    return toJDoubleArray( aEnv, out );
}


JNI_FN( void, rulesSetViaSizes )( JNIEnv* aEnv, jclass, jlong aRules, jdoubleArray aDiameters, jdoubleArray aDrills )
{
    kp_rules*                 r = ptr<kp_rules>( aRules );
    const std::vector<double> dias = fromJDoubleArray( aEnv, aDiameters );
    const std::vector<double> drills = fromJDoubleArray( aEnv, aDrills );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          {
              if( !r || dias.size() != drills.size() )
                  return 0;

              return kp_rules_via_sizes_set( r, dias.empty() ? nullptr : dias.data(),
                                             drills.empty() ? nullptr : drills.data(),
                                             static_cast<int32_t>( dias.size() ), aErr, aSize );
          } );
}


/** Returns interleaved `[width0, gap0, viaGap0, ...]`. */
JNI_FN( jdoubleArray, rulesDiffPairSizes )( JNIEnv* aEnv, jclass, jlong aRules )
{
    const kp_rules*     r = ptr<kp_rules>( aRules );
    std::vector<double> out;

    if( r )
    {
        const int32_t count = kp_rules_diff_pair_sizes_get( r, nullptr, nullptr, nullptr, 0 );

        if( count > 0 )
        {
            std::vector<double> widths( static_cast<size_t>( count ) );
            std::vector<double> gaps( static_cast<size_t>( count ) );
            std::vector<double> viaGaps( static_cast<size_t>( count ) );
            kp_rules_diff_pair_sizes_get( r, widths.data(), gaps.data(), viaGaps.data(), count );
            out.reserve( static_cast<size_t>( count ) * 3 );

            for( int32_t i = 0; i < count; ++i )
            {
                out.push_back( widths[static_cast<size_t>( i )] );
                out.push_back( gaps[static_cast<size_t>( i )] );
                out.push_back( viaGaps[static_cast<size_t>( i )] );
            }
        }
    }

    return toJDoubleArray( aEnv, out );
}


JNI_FN( void, rulesSetDiffPairSizes )( JNIEnv* aEnv, jclass, jlong aRules, jdoubleArray aWidths, jdoubleArray aGaps,
                                       jdoubleArray aViaGaps )
{
    kp_rules*                 r = ptr<kp_rules>( aRules );
    const std::vector<double> widths = fromJDoubleArray( aEnv, aWidths );
    const std::vector<double> gaps = fromJDoubleArray( aEnv, aGaps );
    const std::vector<double> viaGaps = fromJDoubleArray( aEnv, aViaGaps );

    edit( aEnv, [&]( char* aErr, size_t aSize )
          {
              if( !r || widths.size() != gaps.size() || widths.size() != viaGaps.size() )
                  return 0;

              return kp_rules_diff_pair_sizes_set( r, widths.empty() ? nullptr : widths.data(),
                                                   gaps.empty() ? nullptr : gaps.data(),
                                                   viaGaps.empty() ? nullptr : viaGaps.data(),
                                                   static_cast<int32_t>( widths.size() ), aErr, aSize );
          } );
}
