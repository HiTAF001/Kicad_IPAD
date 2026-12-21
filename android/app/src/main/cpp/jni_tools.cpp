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


// ---- Netloom board text (kp_board_text_*) ------------------------------------------------

/**
 * Converts Netloom board text using the embedded footprint library pack aPack (0 = none).
 * Returns Object[3]:
 *   [0] jbyteArray (.kicad_pcb bytes when ok, else null)
 *   [1] jintArray  ([ok (0/1), footprints, nets, tracks, vias, zones, severity0, line0, column0, ...])
 *   [2] jobjectArray of String (one message per issue)
 */
JNI_FN( jobjectArray, boardTextConvert )( JNIEnv* aEnv, jclass, jlong aPack, jbyteArray aText )
{
    const ByteView    bytes( aEnv, aText );
    const kp_libpack* pack = libpackPtr( aPack );
    kp_board_text*    res = kp_board_text_convert( bytes.data() ? bytes.data() : "", bytes.size(), pack );

    jclass objectClass = aEnv->FindClass( "java/lang/Object" );

    if( !objectClass )
    {
        if( res )
            kp_board_text_free( res );

        return nullptr;
    }

    jobjectArray out = aEnv->NewObjectArray( 3, objectClass, nullptr );
    aEnv->DeleteLocalRef( objectClass );

    if( !out )
    {
        if( res )
            kp_board_text_free( res );

        return nullptr;
    }

    const bool ok = res && kp_board_text_ok( res ) != 0;

    if( ok )
    {
        size_t      outLen = 0;
        const char* outText = kp_board_text_output( res, &outLen );

        if( outText )
        {
            jbyteArray boardBytes = toJByteArray( aEnv, outText, outLen );

            if( boardBytes )
            {
                aEnv->SetObjectArrayElement( out, 0, boardBytes );
                aEnv->DeleteLocalRef( boardBytes );
            }
        }
    }

    int32_t counts[5] = {};

    if( res )
        kp_board_text_counts( res, counts );

    const int32_t issueCount = res ? std::max<int32_t>( kp_board_text_issue_count( res ), 0 ) : 0;

    std::vector<int32_t> ints;
    ints.reserve( 6 + static_cast<size_t>( issueCount ) * 3 );
    ints.push_back( ok ? 1 : 0 );

    for( int i = 0; i < 5; i++ )
        ints.push_back( counts[i] );

    std::vector<std::string> messages;
    messages.reserve( static_cast<size_t>( issueCount ) );

    for( int32_t i = 0; i < issueCount; i++ )
    {
        int32_t     severity = KP_TEXT_ERROR;
        int32_t     line = 0;
        int32_t     column = 0;
        const char* msg = kp_board_text_issue( res, i, &severity, &line, &column );
        ints.push_back( severity );
        ints.push_back( line );
        ints.push_back( column );
        messages.emplace_back( msg ? msg : "" );
    }

    if( res )
        kp_board_text_free( res );

    jintArray jInts = toJIntArray( aEnv, ints );

    if( jInts )
    {
        aEnv->SetObjectArrayElement( out, 1, jInts );
        aEnv->DeleteLocalRef( jInts );
    }

    jobjectArray jMessages = toJStringArray( aEnv, messages );

    if( jMessages )
    {
        aEnv->SetObjectArrayElement( out, 2, jMessages );
        aEnv->DeleteLocalRef( jMessages );
    }

    return out;
}
