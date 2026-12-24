/*
 * Netloom - PCB design for Android
 * Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.
 *
 * JNI bindings for footprint library tables, part generation, impedance calculators and field
 * solver, board stackup, dielectric materials, net class impedance rules and Eagle conversion.
 */
#include "jni_util.h"

#include <algorithm>
#include <string>
#include <vector>

using namespace jni;

namespace
{

jobjectArray takeLibgen( JNIEnv* aEnv, kp_libgen* aResult )
{
    if( !aResult )
    {
        throwNetloom( aEnv, "Out of memory." );
        return nullptr;
    }

    if( kp_libgen_ok( aResult ) == 0 )
    {
        const char*       err = kp_libgen_error( aResult );
        const std::string msg = err && *err ? err : "Library generation failed.";
        kp_libgen_free( aResult );
        throwNetloom( aEnv, msg.c_str() );
        return nullptr;
    }

    const int32_t            warnCount = kp_libgen_warning_count( aResult );
    std::vector<std::string> out;
    out.reserve( 2 + static_cast<size_t>( std::max( warnCount, 0 ) ) );

    const char* name = kp_libgen_name( aResult );
    out.emplace_back( name ? name : "" );

    size_t      textLen = 0;
    const char* text = kp_libgen_text( aResult, &textLen );
    out.emplace_back( text ? text : "", text ? textLen : 0 );

    for( int32_t i = 0; i < warnCount; i++ )
    {
        const char* w = kp_libgen_warning( aResult, i );
        out.emplace_back( w ? w : "" );
    }

    kp_libgen_free( aResult );
    return toJStringArray( aEnv, out );
}


jdoubleArray toLineZ( JNIEnv* aEnv, const kp_line_z& aLine )
{
    const double out[3] = { aLine.z0, aLine.eps_eff, aLine.delay_ps_per_cm };
    return toJDoubleArray( aEnv, out, 3 );
}


jdoubleArray toPairZ( JNIEnv* aEnv, const kp_pair_z& aPair )
{
    const double out[7] = {
        aPair.z0_even,      aPair.z0_odd,         aPair.z_diff,
        aPair.eps_eff_even, aPair.eps_eff_odd,
        aPair.delay_even_ps_per_cm, aPair.delay_odd_ps_per_cm
    };
    return toJDoubleArray( aEnv, out, 7 );
}

} // namespace


// ---- Footprint library table (kp_fp_lib_table_*) -----------------------------------------

/** 3 strings per table row: name, uri (unexpanded), description. */
JNI_FN( jobjectArray, libTable )( JNIEnv* aEnv, jclass, jbyteArray aData )
{
    ByteView                 bytes( aEnv, aData );
    std::vector<std::string> out;

    if( !bytes.empty() )
    {
        kp_fp_lib_table* table = kp_fp_lib_table_parse( bytes.data(), bytes.size() );

        if( table )
        {
            const int32_t count = kp_fp_lib_table_count( table );
            out.reserve( static_cast<size_t>( std::max( count, 0 ) ) * 3 );

            for( int32_t i = 0; i < count; i++ )
            {
                const char* name = kp_fp_lib_table_name( table, i );
                const char* uri = kp_fp_lib_table_uri( table, i );
                const char* descr = kp_fp_lib_table_descr( table, i );
                out.emplace_back( name ? name : "" );
                out.emplace_back( uri ? uri : "" );
                out.emplace_back( descr ? descr : "" );
            }

            kp_fp_lib_table_free( table );
        }
    }

    return toJStringArray( aEnv, out );
}


// ---- Datasheet library generator (kp_libgen_*) -------------------------------------------

/** Returns [name, text, warnings...] or throws NetloomException on failure. */
JNI_FN( jobjectArray, libgenFootprint )( JNIEnv* aEnv, jclass, jbyteArray aJson )
{
    ByteView bytes( aEnv, aJson );
    return takeLibgen( aEnv, kp_libgen_footprint( bytes.data(), bytes.size() ) );
}


/** Returns [name, text, warnings...] or throws NetloomException on failure. */
JNI_FN( jobjectArray, libgenSymbol )( JNIEnv* aEnv, jclass, jbyteArray aJson )
{
    ByteView bytes( aEnv, aJson );
    return takeLibgen( aEnv, kp_libgen_symbol( bytes.data(), bytes.size() ) );
}


/** Returns [name, text, warnings...] or throws NetloomException on failure. library may be null. */
JNI_FN( jobjectArray, libgenPutSymbols )( JNIEnv* aEnv, jclass, jbyteArray aLibrary, jbyteArray aSymbolLib )
{
    ByteView lib( aEnv, aLibrary );
    ByteView sym( aEnv, aSymbolLib );
    return takeLibgen( aEnv,
                       kp_libgen_put_symbols( lib.size() > 0 ? lib.data() : nullptr, lib.size(), sym.data(),
                                              sym.size() ) );
}


/** Returns [name, text, warnings...] or throws NetloomException on failure. table may be null. */
JNI_FN( jobjectArray, libgenPutTableRow )( JNIEnv* aEnv, jclass, jbyteArray aTable, jboolean aSymbols, jstring aName,
                                           jstring aUri, jstring aDescr )
{
    ByteView          tbl( aEnv, aTable );
    const std::string name = fromJString( aEnv, aName );
    const std::string uri = fromJString( aEnv, aUri );
    const std::string descr = fromJString( aEnv, aDescr );
    return takeLibgen( aEnv,
                       kp_libgen_put_table_row( tbl.size() > 0 ? tbl.data() : nullptr, tbl.size(), aSymbols ? 1 : 0,
                                                name.c_str(), uri.c_str(), descr.c_str() ) );
}


// ---- Transmission line impedance (kp_calc_*, kp_field_*) ---------------------------------

/** 3 doubles: z0, eps_eff, delay_ps_per_cm. */
JNI_FN( jdoubleArray, calcMicrostrip )( JNIEnv* aEnv, jclass, jdouble aEr, jdouble aH, jdouble aT, jdouble aW,
                                        jdouble aFreq )
{
    return toLineZ( aEnv, kp_calc_microstrip( aEr, aH, aT, aW, aFreq ) );
}


/** 3 doubles: z0, eps_eff, delay_ps_per_cm. */
JNI_FN( jdoubleArray, calcStripline )( JNIEnv* aEnv, jclass, jdouble aEr, jdouble aH, jdouble aT, jdouble aW,
                                       jdouble aA, jdouble aFreq )
{
    return toLineZ( aEnv, kp_calc_stripline( aEr, aH, aT, aW, aA, aFreq ) );
}


/** 7 doubles: z0_even, z0_odd, z_diff, eps_eff_even, eps_eff_odd, delay_even_ps_per_cm, delay_odd_ps_per_cm. */
JNI_FN( jdoubleArray, calcCoupledMicrostrip )( JNIEnv* aEnv, jclass, jdouble aEr, jdouble aH, jdouble aT, jdouble aW,
                                               jdouble aS, jdouble aFreq )
{
    return toPairZ( aEnv, kp_calc_coupled_microstrip( aEr, aH, aT, aW, aS, aFreq ) );
}


/** 7 doubles: z0_even, z0_odd, z_diff, eps_eff_even, eps_eff_odd, delay_even_ps_per_cm, delay_odd_ps_per_cm. */
JNI_FN( jdoubleArray, calcCoupledStripline )( JNIEnv* aEnv, jclass, jdouble aEr, jdouble aH, jdouble aT, jdouble aW,
                                              jdouble aS, jdouble aA, jdouble aFreq )
{
    return toPairZ( aEnv, kp_calc_coupled_stripline( aEr, aH, aT, aW, aS, aA, aFreq ) );
}


JNI_FN( jdouble, calcMicrostripWidth )( JNIEnv*, jclass, jdouble aEr, jdouble aH, jdouble aT, jdouble aZ0,
                                        jdouble aFreq )
{
    return kp_calc_microstrip_width( aEr, aH, aT, aZ0, aFreq );
}


JNI_FN( jdouble, calcStriplineWidth )( JNIEnv*, jclass, jdouble aEr, jdouble aH, jdouble aT, jdouble aZ0, jdouble aA,
                                       jdouble aFreq )
{
    return kp_calc_stripline_width( aEr, aH, aT, aZ0, aA, aFreq );
}


JNI_FN( jdouble, calcCoupledMicrostripWidth )( JNIEnv*, jclass, jdouble aEr, jdouble aH, jdouble aT, jdouble aZDiff,
                                               jdouble aS, jdouble aFreq )
{
    return kp_calc_coupled_microstrip_width( aEr, aH, aT, aZDiff, aS, aFreq );
}


JNI_FN( jdouble, calcCoupledStriplineWidth )( JNIEnv*, jclass, jdouble aEr, jdouble aH, jdouble aT, jdouble aZDiff,
                                              jdouble aS, jdouble aA, jdouble aFreq )
{
    return kp_calc_coupled_stripline_width( aEr, aH, aT, aZDiff, aS, aA, aFreq );
}


/** 3 doubles: z0, eps_eff, delay_ps_per_cm. */
JNI_FN( jdoubleArray, calcCoveredMicrostrip )( JNIEnv* aEnv, jclass, jdouble aEr, jdouble aH, jdouble aT, jdouble aW,
                                               jdouble aD, jdouble aErCover, jdouble aFreq )
{
    return toLineZ( aEnv, kp_calc_covered_microstrip( aEr, aH, aT, aW, aD, aErCover, aFreq ) );
}


JNI_FN( jdouble, calcCoveredMicrostripWidth )( JNIEnv*, jclass, jdouble aEr, jdouble aH, jdouble aT, jdouble aZ0,
                                               jdouble aD, jdouble aErCover, jdouble aFreq )
{
    return kp_calc_covered_microstrip_width( aEr, aH, aT, aZ0, aD, aErCover, aFreq );
}


/** 3 doubles: z0, eps_eff, delay_ps_per_cm. */
JNI_FN( jdoubleArray, fieldCoveredMicrostrip )( JNIEnv* aEnv, jclass, jdouble aEr, jdouble aH, jdouble aT, jdouble aW,
                                                jdouble aD, jdouble aErCover )
{
    return toLineZ( aEnv, kp_field_covered_microstrip( aEr, aH, aT, aW, aD, aErCover ) );
}


/** 3 doubles: z0, eps_eff, delay_ps_per_cm. */
JNI_FN( jdoubleArray, fieldCoplanar )( JNIEnv* aEnv, jclass, jdouble aEr, jdouble aH, jdouble aT, jdouble aW,
                                       jdouble aS, jboolean aGrounded )
{
    return toLineZ( aEnv, kp_field_coplanar( aEr, aH, aT, aW, aS, aGrounded ? 1 : 0 ) );
}


JNI_FN( jdouble, fieldCoveredMicrostripWidth )( JNIEnv*, jclass, jdouble aEr, jdouble aH, jdouble aT, jdouble aZ0,
                                                jdouble aD, jdouble aErCover )
{
    return kp_field_covered_microstrip_width( aEr, aH, aT, aZ0, aD, aErCover );
}


JNI_FN( jdouble, fieldCoplanarWidth )( JNIEnv*, jclass, jdouble aEr, jdouble aH, jdouble aT, jdouble aZ0, jdouble aS,
                                       jboolean aGrounded )
{
    return kp_field_coplanar_width( aEr, aH, aT, aZ0, aS, aGrounded ? 1 : 0 );
}


// ---- Board stackup, materials and trace geometry -----------------------------------------

/**
 * 4 doubles per stackup layer (thickness, epsilon_r, loss_tangent, sublayers),
 * followed by from_file (0 or 1) as the last element.
 */
JNI_FN( jdoubleArray, stackupLayerNumbers )( JNIEnv* aEnv, jclass, jlong aBoard )
{
    const kp_board*     b = boardPtr( aBoard );
    std::vector<double> out;

    if( b )
    {
        int32_t       fromFile = 0;
        const int32_t count = kp_board_stackup_count( b, &fromFile );
        out.reserve( static_cast<size_t>( std::max( count, 0 ) ) * 4 + 1 );

        for( int32_t i = 0; i < count; i++ )
        {
            const kp_stackup_layer layer = kp_board_stackup_layer( b, i );
            out.push_back( layer.thickness );
            out.push_back( layer.epsilon_r );
            out.push_back( layer.loss_tangent );
            out.push_back( static_cast<double>( layer.sublayers ) );
        }

        out.push_back( fromFile != 0 ? 1.0 : 0.0 );
    }
    else
    {
        out.push_back( 0.0 );
    }

    return toJDoubleArray( aEnv, out );
}


/**
 * 3 strings per stackup layer (name, type, material),
 * followed by the board copper finish as the last element.
 */
JNI_FN( jobjectArray, stackupLayerTexts )( JNIEnv* aEnv, jclass, jlong aBoard )
{
    const kp_board*          b = boardPtr( aBoard );
    std::vector<std::string> out;

    if( b )
    {
        const int32_t count = kp_board_stackup_count( b, nullptr );
        out.reserve( static_cast<size_t>( std::max( count, 0 ) ) * 3 + 1 );

        for( int32_t i = 0; i < count; i++ )
        {
            const kp_stackup_layer layer = kp_board_stackup_layer( b, i );
            out.emplace_back( layer.name ? layer.name : "" );
            out.emplace_back( layer.type ? layer.type : "" );
            out.emplace_back( layer.material ? layer.material : "" );
        }

        const char* finish = kp_board_copper_finish( b );
        out.emplace_back( finish ? finish : "" );
    }
    else
    {
        out.emplace_back( "" );
    }

    return toJStringArray( aEnv, out );
}


/** 3 doubles per sublayer of a stackup layer: thickness, epsilon_r, loss_tangent. */
JNI_FN( jdoubleArray, stackupSubNumbers )( JNIEnv* aEnv, jclass, jlong aBoard, jint aLayer )
{
    const kp_board*     b = boardPtr( aBoard );
    std::vector<double> out;

    if( b && aLayer >= 0 && aLayer < kp_board_stackup_count( b, nullptr ) )
    {
        const int32_t subCount = kp_board_stackup_layer( b, aLayer ).sublayers;
        out.reserve( static_cast<size_t>( std::max( subCount, 0 ) ) * 3 );

        for( int32_t s = 0; s < subCount; s++ )
        {
            const kp_stackup_sub sub = kp_board_stackup_sub( b, aLayer, s );
            out.push_back( sub.thickness );
            out.push_back( sub.epsilon_r );
            out.push_back( sub.loss_tangent );
        }
    }

    return toJDoubleArray( aEnv, out );
}


/** 1 material string per sublayer of a stackup layer. */
JNI_FN( jobjectArray, stackupSubMaterials )( JNIEnv* aEnv, jclass, jlong aBoard, jint aLayer )
{
    const kp_board*          b = boardPtr( aBoard );
    std::vector<std::string> out;

    if( b && aLayer >= 0 && aLayer < kp_board_stackup_count( b, nullptr ) )
    {
        const int32_t subCount = kp_board_stackup_layer( b, aLayer ).sublayers;
        out.reserve( static_cast<size_t>( std::max( subCount, 0 ) ) );

        for( int32_t s = 0; s < subCount; s++ )
        {
            const kp_stackup_sub sub = kp_board_stackup_sub( b, aLayer, s );
            out.emplace_back( sub.material ? sub.material : "" );
        }
    }

    return toJStringArray( aEnv, out );
}


/**
 * Applies stackup edits in one undo step:
 * indices = 2 ints per change (layer, sub),
 * values = 3 doubles per change (thickness, epsilon_r, loss_tangent; negative = unchanged),
 * materials = 1 nullable String per change (null = unchanged),
 * copperFinish = nullable String (null = unchanged).
 */
JNI_FN( void, editStackup )( JNIEnv* aEnv, jclass, jlong aDoc, jlong aBoard, jintArray aIndices, jdoubleArray aValues,
                             jobjectArray aMaterials, jstring aCopperFinish )
{
    kp_doc*                    doc = ptr<kp_doc>( aDoc );
    const kp_board*            b = boardPtr( aBoard );
    const std::vector<int32_t> indices = fromJIntArray( aEnv, aIndices );
    const std::vector<double>  values = fromJDoubleArray( aEnv, aValues );
    const size_t               count = std::min( indices.size() / 2, values.size() / 3 );
    const jsize                matLen = aMaterials ? aEnv->GetArrayLength( aMaterials ) : 0;

    std::vector<std::string>       matStorage( count );
    std::vector<uint8_t>           hasMat( count, 0 );
    std::vector<kp_stackup_change> changes( count );

    for( size_t i = 0; i < count; i++ )
    {
        if( static_cast<jsize>( i ) < matLen )
        {
            jstring s = static_cast<jstring>( aEnv->GetObjectArrayElement( aMaterials, static_cast<jsize>( i ) ) );

            if( s )
            {
                matStorage[i] = fromJString( aEnv, s );
                hasMat[i] = 1;
                aEnv->DeleteLocalRef( s );
            }
        }

        changes[i].layer = indices[i * 2];
        changes[i].sub = indices[i * 2 + 1];
        changes[i].thickness = values[i * 3];
        changes[i].material = hasMat[i] ? matStorage[i].c_str() : nullptr;
        changes[i].epsilon_r = values[i * 3 + 1];
        changes[i].loss_tangent = values[i * 3 + 2];
    }

    const bool        hasFinish = aCopperFinish != nullptr;
    const std::string finish = hasFinish ? fromJString( aEnv, aCopperFinish ) : std::string();

    edit( aEnv,
          [&]( char* aErr, size_t aSize )
          {
              return doc && b ? kp_edit_set_stackup( doc, b, changes.empty() ? nullptr : changes.data(),
                                                     static_cast<int32_t>( changes.size() ),
                                                     hasFinish ? finish.c_str() : nullptr, aErr, aSize )
                              : 0;
          } );
}


/** 4 doubles per dielectric material: mask (0/1), epsilon_r, loss_tangent (<0 = n/a), frequency_ghz (0 = n/a). */
JNI_FN( jdoubleArray, materialNumbers )( JNIEnv* aEnv, jclass )
{
    const int32_t       count = kp_material_count();
    std::vector<double> out;
    out.reserve( static_cast<size_t>( std::max( count, 0 ) ) * 4 );

    for( int32_t i = 0; i < count; i++ )
    {
        const kp_material m = kp_material_at( i );
        out.push_back( static_cast<double>( m.mask ) );
        out.push_back( m.epsilon_r );
        out.push_back( m.loss_tangent );
        out.push_back( m.frequency_ghz );
    }

    return toJDoubleArray( aEnv, out );
}


/** 2 strings per dielectric material: name, source. */
JNI_FN( jobjectArray, materialTexts )( JNIEnv* aEnv, jclass )
{
    const int32_t            count = kp_material_count();
    std::vector<std::string> out;
    out.reserve( static_cast<size_t>( std::max( count, 0 ) ) * 2 );

    for( int32_t i = 0; i < count; i++ )
    {
        const kp_material m = kp_material_at( i );
        out.emplace_back( m.name ? m.name : "" );
        out.emplace_back( m.source ? m.source : "" );
    }

    return toJStringArray( aEnv, out );
}


/** 6 doubles: kind (KP_TRACE_*), t, h, a, epsilon_r, loss_tangent. */
JNI_FN( jdoubleArray, traceGeometry )( JNIEnv* aEnv, jclass, jlong aBoard, jstring aCopperLayer )
{
    const kp_board* b = boardPtr( aBoard );

    if( !b )
    {
        const double empty[6] = {};
        return toJDoubleArray( aEnv, empty, 6 );
    }

    const std::string       layer = fromJString( aEnv, aCopperLayer );
    const kp_trace_geometry g = kp_board_trace_geometry( b, layer.c_str() );
    const double            out[6] = {
        static_cast<double>( g.kind ), g.t, g.h, g.a, g.epsilon_r, g.loss_tangent
    };
    return toJDoubleArray( aEnv, out, 6 );
}


// ---- Net class target impedance (kp_zrules_*) --------------------------------------------

JNI_FN( jlong, zrulesOpen )( JNIEnv* aEnv, jclass, jlong aBoard, jbyteArray aProjectJson, jbyteArray aDru )
{
    const kp_board* b = boardPtr( aBoard );

    if( !b )
        return 0;

    ByteView   pro( aEnv, aProjectJson );
    ByteView   dru( aEnv, aDru );
    kp_zrules* r = kp_zrules_open( b, pro.size() > 0 ? pro.data() : nullptr, pro.size(),
                                   dru.size() > 0 ? dru.data() : nullptr, dru.size() );
    return handle( r );
}


JNI_FN( void, zrulesFree )( JNIEnv*, jclass, jlong aRules )
{
    if( auto* r = ptr<kp_zrules>( aRules ) )
        kp_zrules_free( r );
}


JNI_FN( jobjectArray, zrulesClassNames )( JNIEnv* aEnv, jclass, jlong aRules )
{
    const kp_zrules*         r = ptr<kp_zrules>( aRules );
    std::vector<std::string> out;

    if( r )
    {
        const int32_t count = kp_zrules_class_count( r );
        out.reserve( static_cast<size_t>( std::max( count, 0 ) ) );

        for( int32_t i = 0; i < count; i++ )
        {
            const char* name = kp_zrules_class_name( r, i );
            out.emplace_back( name ? name : "" );
        }
    }

    return toJStringArray( aEnv, out );
}


/** 4 doubles: z0, z_diff, gap, tolerance. */
JNI_FN( jdoubleArray, zrulesTarget )( JNIEnv* aEnv, jclass, jlong aRules, jint aCls )
{
    const kp_zrules* r = ptr<kp_zrules>( aRules );
    kp_ztarget       t = {};

    if( r )
        t = kp_zrules_target( r, aCls );

    const double out[4] = { t.z0, t.z_diff, t.gap, t.tolerance };
    return toJDoubleArray( aEnv, out, 4 );
}


JNI_FN( void, zrulesSetTarget )( JNIEnv*, jclass, jlong aRules, jint aCls, jdouble aZ0, jdouble aZDiff, jdouble aGap,
                                 jdouble aTolerance )
{
    if( auto* r = ptr<kp_zrules>( aRules ) )
        kp_zrules_set_target( r, aCls, { aZ0, aZDiff, aGap, aTolerance } );
}


/** Length limits: minimum, maximum, skew, pair-only skew, maximum vias. */
JNI_FN( jdoubleArray, zrulesLimits )( JNIEnv* aEnv, jclass, jlong aRules, jint aCls )
{
    const kp_zrules* r = ptr<kp_zrules>( aRules );
    kp_length_limits l = {};
    l.skew_in_pairs = 1;
    l.max_vias = -1;

    if( r )
        l = kp_zrules_limits( r, aCls );

    const double out[5] = { l.min, l.max, l.skew, static_cast<double>( l.skew_in_pairs ),
                            static_cast<double>( l.max_vias ) };
    return toJDoubleArray( aEnv, out, 5 );
}


JNI_FN( void, zrulesSetLimits )( JNIEnv*, jclass, jlong aRules, jint aCls, jdouble aMin, jdouble aMax,
                                 jdouble aSkew, jboolean aInPairs, jint aVias )
{
    if( auto* r = ptr<kp_zrules>( aRules ) )
        kp_zrules_set_limits( r, aCls, { aMin, aMax, aSkew, aInPairs ? 1 : 0, aVias } );
}


/** Interleaved net indices and lengths, shortest first. */
JNI_FN( jdoubleArray, zrulesLengths )( JNIEnv* aEnv, jclass, jlong aRules, jlong aBoard, jint aCls )
{
    kp_zrules*          r = ptr<kp_zrules>( aRules );
    const kp_board*     b = boardPtr( aBoard );
    std::vector<double> out;

    if( r && b )
    {
        const kp_class_lengths lengths = kp_zrules_lengths( r, b, aCls );

        for( int32_t i = 0; i < lengths.nets; ++i )
        {
            int32_t      net = 0;
            const double length = kp_zrules_net_length( r, b, aCls, i, &net );
            out.push_back( static_cast<double>( net ) );
            out.push_back( length );
        }
    }

    return toJDoubleArray( aEnv, out );
}


/** Copper layer names of the stackup, top to bottom. */
JNI_FN( jobjectArray, zrulesLayerNames )( JNIEnv* aEnv, jclass, jlong aRules )
{
    kp_zrules*               r = ptr<kp_zrules>( aRules );
    std::vector<std::string> out;

    if( r && kp_zrules_class_count( r ) > 0 )
    {
        const int32_t count = kp_zrules_layer_count( r );
        out.reserve( static_cast<size_t>( std::max( count, 0 ) ) );

        for( int32_t i = 0; i < count; i++ )
        {
            const kp_zwidth w = kp_zrules_width( r, 0, i );
            out.emplace_back( w.layer ? w.layer : "" );
        }
    }

    return toJStringArray( aEnv, out );
}


/**
 * 7 doubles per copper layer for a net class:
 * 0 kind (KP_TRACE_*), 1 width, 2 width_min, 3 width_max, 4 pair_width, 5 pair_min, 6 pair_max.
 */
JNI_FN( jdoubleArray, zrulesWidthNumbers )( JNIEnv* aEnv, jclass, jlong aRules, jint aCls )
{
    kp_zrules*          r = ptr<kp_zrules>( aRules );
    std::vector<double> out;

    if( r )
    {
        const int32_t count = kp_zrules_layer_count( r );
        out.reserve( static_cast<size_t>( std::max( count, 0 ) ) * 7 );

        for( int32_t i = 0; i < count; i++ )
        {
            const kp_zwidth w = kp_zrules_width( r, aCls, i );
            out.push_back( static_cast<double>( w.kind ) );
            out.push_back( w.width );
            out.push_back( w.width_min );
            out.push_back( w.width_max );
            out.push_back( w.pair_width );
            out.push_back( w.pair_min );
            out.push_back( w.pair_max );
        }
    }

    return toJDoubleArray( aEnv, out );
}


/** 2 strings: rewritten .kicad_dru text, comma-separated skipped class names ("" if none). */
JNI_FN( jobjectArray, zrulesDru )( JNIEnv* aEnv, jclass, jlong aRules )
{
    kp_zrules*               r = ptr<kp_zrules>( aRules );
    std::vector<std::string> out( 2 );

    if( r )
    {
        size_t      len = 0;
        const char* skipped = nullptr;
        const char* text = kp_zrules_dru( r, &len, &skipped );
        out[0].assign( text ? text : "", text ? len : 0 );
        out[1] = skipped ? skipped : "";
    }

    return toJStringArray( aEnv, out );
}


// ---- Autodesk Eagle conversion (kp_eagle_convert) ----------------------------------------

/** Converts an Eagle .brd/.sch into KiCad 10 files: 2 strings per file (name, text). */
JNI_FN( jobjectArray, eagleConvert )( JNIEnv* aEnv, jclass, jbyteArray aData, jstring aBaseName )
{
    ByteView          bytes( aEnv, aData );
    const std::string baseName = fromJString( aEnv, aBaseName );
    char              error[1024] = "";
    kp_fab_input*     converted = bytes.empty()
                                      ? nullptr
                                      : kp_eagle_convert( bytes.data(), bytes.size(), baseName.c_str(), error,
                                                          sizeof( error ) );

    if( !converted )
    {
        throwNetloom( aEnv, error[0] ? error : "The file could not be converted." );
        return nullptr;
    }

    const int32_t            count = kp_fab_input_count( converted );
    std::vector<std::string> out;
    out.reserve( static_cast<size_t>( std::max( count, 0 ) ) * 2 );

    for( int32_t i = 0; i < count; i++ )
    {
        const char* name = kp_fab_input_name( converted, i );
        size_t      len = 0;
        const char* data = kp_fab_input_data( converted, i, &len );
        out.emplace_back( name ? name : "" );
        out.emplace_back( data ? data : "", data ? len : 0 );
    }

    kp_fab_input_free( converted );
    return toJStringArray( aEnv, out );
}


// ---- One-file projects (kp_project_*) ----------------------------------------------------

JNI_FN( jboolean, dataIsZip )( JNIEnv* aEnv, jclass, jbyteArray aData )
{
    ByteView bytes( aEnv, aData );
    return !bytes.empty() && kp_data_is_zip( bytes.data(), bytes.size() );
}


/** Name and content of every file in turn; the files are freed. */
static jobjectArray toJFiles( JNIEnv* aEnv, kp_fab_input* aFiles )
{
    const int32_t count = std::max( kp_fab_input_count( aFiles ), 0 );
    jclass        object = aEnv->FindClass( "java/lang/Object" );
    jobjectArray  out = object ? aEnv->NewObjectArray( count * 2, object, nullptr ) : nullptr;

    for( int32_t i = 0; out && i < count; i++ )
    {
        size_t      len = 0;
        const char* data = kp_fab_input_data( aFiles, i, &len );
        jstring     name = toJString( aEnv, kp_fab_input_name( aFiles, i ) );
        jbyteArray  content = toJByteArray( aEnv, data, data ? len : 0 );

        // out of memory: the exception is on its way
        if( aEnv->ExceptionCheck() )
            break;

        aEnv->SetObjectArrayElement( out, i * 2, name );
        aEnv->SetObjectArrayElement( out, i * 2 + 1, content );
        aEnv->DeleteLocalRef( name );
        aEnv->DeleteLocalRef( content );
    }

    kp_fab_input_free( aFiles );
    return out;
}


/** Every file of the project: its path (String) and its content (byte[]) in turn. */
JNI_FN( jobjectArray, projectUnpack )( JNIEnv* aEnv, jclass, jbyteArray aData )
{
    ByteView      bytes( aEnv, aData );
    char          error[512] = "";
    kp_fab_input* files = bytes.empty() ? nullptr : kp_project_unpack( bytes.data(), bytes.size(), error, sizeof( error ) );

    if( !files )
    {
        throwNetloom( aEnv, error[0] ? error : "The file could not be opened." );
        return nullptr;
    }

    return toJFiles( aEnv, files );
}


/** The files of a project from scratch. */
JNI_FN( jobjectArray, projectNew )( JNIEnv* aEnv, jclass, jstring aName, jstring aFallback )
{
    const std::string name = fromJString( aEnv, aName ), fallback = fromJString( aEnv, aFallback );
    return toJFiles( aEnv, kp_project_new( name.c_str(), fallback.c_str() ) );
}


/** The empty board that a project with only its schematic still needs. */
JNI_FN( jobjectArray, projectNewBoard )( JNIEnv* aEnv, jclass, jobjectArray aNames, jobjectArray aDatas )
{
    FileSet files( aEnv, aNames, aDatas, true );
    return toJFiles( aEnv, kp_project_new_board( files.get() ) );
}


JNI_FN( jbyteArray, projectPack )( JNIEnv* aEnv, jclass, jobjectArray aNames, jobjectArray aDatas, jstring aDate )
{
    FileSet           files( aEnv, aNames, aDatas, true );
    const std::string date = fromJString( aEnv, aDate );
    char              error[512] = "";
    size_t            len = 0;
    const char*       data = files.get() ? kp_project_pack( files.get(), date.c_str(), &len, error, sizeof( error ) ) : nullptr;

    if( !data || !len )
    {
        throwNetloom( aEnv, error[0] ? error : "The file could not be written." );
        return nullptr;
    }

    return toJByteArray( aEnv, data, len );
}


JNI_FN( jstring, projectCheck )( JNIEnv* aEnv, jclass, jobjectArray aNames, jobjectArray aDatas )
{
    FileSet     files( aEnv, aNames, aDatas, true );
    const char* text = files.get() ? kp_project_check( files.get() ) : nullptr;
    return toJString( aEnv, text ? text : "" );
}


JNI_FN( jstring, calcToolsJson )( JNIEnv* aEnv, jclass )
{
    return toJString( aEnv, kp_calc_tools_json() );
}


JNI_FN( jstring, calcToolRunJson )( JNIEnv* aEnv, jclass, jint aTool, jobjectArray aValues )
{
    const std::vector<std::string> values = fromJStringArray( aEnv, aValues );
    std::vector<const char*>       texts;

    for( const std::string& value : values )
        texts.push_back( value.c_str() );

    return toJString( aEnv, kp_calc_tool_run_json( aTool, texts.data(), static_cast<int32_t>( texts.size() ) ) );
}
