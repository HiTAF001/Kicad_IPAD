# ctest helper: in-place editing of .kicad_pro design rules, net classes, patterns and size lists.
file( REMOVE_RECURSE ${OUT} )
file( MAKE_DIRECTORY ${OUT} )

function( run NAME INPUT EXPECT )
    set( out_file "${OUT}/${NAME}.kicad_pro" )
    execute_process( COMMAND ${KPCLI} rules ${INPUT} ${out_file} ${ARGN}
                     RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err )

    if( EXPECT STREQUAL "ok" )
        if( NOT rc EQUAL 0 )
            message( FATAL_ERROR "${NAME} failed (${rc}):\n${out}\n${err}" )
        endif()

        if( NOT EXISTS "${out_file}" )
            message( FATAL_ERROR "${NAME}: output file was not written" )
        endif()

        set( LAST_OUT "${out}" PARENT_SCOPE )
    elseif( EXPECT STREQUAL "refused" )
        if( NOT rc EQUAL 1 )
            message( FATAL_ERROR "${NAME}: expected exit code 1, got ${rc}:\n${out}\n${err}" )
        endif()

        if( err STREQUAL "" )
            message( FATAL_ERROR "${NAME}: expected an error message on stderr" )
        endif()

        if( EXISTS "${out_file}" )
            message( FATAL_ERROR "${NAME}: refused op must not write output file" )
        endif()
    endif()
endfunction()

function( same NAME )
    execute_process( COMMAND ${CMAKE_COMMAND} -E compare_files ${IN} ${OUT}/${NAME}.kicad_pro
                     RESULT_VARIABLE differs )

    if( NOT differs EQUAL 0 )
        message( FATAL_ERROR "${NAME}: output differs from original fixture" )
    endif()
endfunction()

# 1. No-op (0 ops) = exact same bytes, valid one-line JSON summary.
run( noop ${IN} ok )
same( noop )
string( STRIP "${LAST_OUT}" summary )
if( summary MATCHES "\n" )
    message( FATAL_ERROR "noop: stdout must be a single line of JSON" )
endif()
string( JSON r_clr GET "${summary}" rules min_clearance )
string( JSON r_spk GET "${summary}" rules min_resolved_spokes )
string( JSON c0_name GET "${summary}" classes 0 name )
string( JSON c1_name GET "${summary}" classes 1 name )
string( JSON p0_pat GET "${summary}" patterns 0 0 )
string( JSON p0_cls GET "${summary}" patterns 0 1 )
string( JSON tw_len LENGTH "${summary}" tracks )
string( JSON via_len LENGTH "${summary}" vias )
string( JSON dp_len LENGTH "${summary}" pairs )
if( NOT r_clr EQUAL 0.2 OR NOT r_spk EQUAL 2 OR NOT c0_name STREQUAL "Default" OR NOT c1_name STREQUAL "POWER"
    OR NOT p0_pat STREQUAL "/VCC*" OR NOT p0_cls STREQUAL "POWER"
    OR NOT tw_len EQUAL 2 OR NOT via_len EQUAL 2 OR NOT dp_len EQUAL 1 )
    message( FATAL_ERROR "noop JSON summary mismatch:\n${summary}" )
endif()

# 2. Setting values to their existing values is a no-op = same bytes.
run( noop_edits ${IN} ok
     set min_clearance=0.2 set min_resolved_spokes=2 set min_text_height=1.0
     class Default clearance=0.2 class Default wire_width=6
     class POWER track_width=0.5 class POWER via_drill=-
     renameclass POWER POWER
     addpattern /VCC* POWER
     tracks 0.2,0.5 vias 0.6/0.3,0.8/0.4 pairs 0.2/0.2/0 )
same( noop_edits )

# 3. Changing values and setting them back = exact same bytes.
run( roundtrip ${IN} ok
     set min_clearance=0.35 set min_clearance=0.2
     set min_resolved_spokes=4 set min_resolved_spokes=2
     set min_text_height=1.5 set min_text_height=1
     class Default via_diameter=0.8 class Default via_drill=0.45
     class Default via_drill=0.3 class Default via_diameter=0.6
     class Default bus_width=20 class Default bus_width=12
     class POWER track_width=0.75 class POWER track_width=0.5
     class POWER via_diameter=1.0 class POWER via_drill=0.5
     class POWER via_diameter=- class POWER via_drill=-
     tracks 0.3,0.6 tracks 0.2,0.5
     vias 1.0/0.5 vias 0.6/0.3,0.8/0.4
     pairs 0.15/0.15/0.2 pairs 0.2/0.2/0 )
same( roundtrip )

# 4. Add + remove a class (with and without values/patterns) = exact same bytes.
run( add_remove ${IN} ok addclass HS removeclass HS )
same( add_remove )

run( add_edit_remove ${IN} ok
     addclass HS class HS track_width=0.15 class HS clearance=0.15
     addpattern /CLK* HS removeclass HS )
same( add_edit_remove )

run( pat_roundtrip ${IN} ok removepattern GND* POWER addpattern GND* POWER )
same( pat_roundtrip )

# 5. Rename class updates patterns and netclass_assignments, leaves unknown keys untouched; rename back = same bytes.
run( renamed ${IN} ok renameclass POWER PWR )
file( READ ${OUT}/renamed.kicad_pro ren_text )
foreach( needle "\"name\": \"PWR\"" "\"netclass\": \"PWR\"" "\"3dviewports\": []" "\"ipc2581\"" "\"schematic\"" )
    string( FIND "${ren_text}" "${needle}" at )
    if( at LESS 0 )
        message( FATAL_ERROR "renamed: missing ${needle}" )
    endif()
endforeach()
string( FIND "${ren_text}" "\"POWER\"" old_at )
if( NOT old_at LESS 0 )
    message( FATAL_ERROR "renamed: stale reference to POWER remains" )
endif()

run( rename_back ${OUT}/renamed.kicad_pro ok renameclass PWR POWER )
same( rename_back )

# 6. Removing a class removes its patterns; inserting a new rule key keeps alphabetical order.
run( removed_power ${IN} ok removeclass POWER set min_connection=0.12 )
string( STRIP "${LAST_OUT}" rem_json )
string( JSON rem_cls_len LENGTH "${rem_json}" classes )
string( JSON rem_pat_len LENGTH "${rem_json}" patterns )
string( JSON rem_conn GET "${rem_json}" rules min_connection )
if( NOT rem_cls_len EQUAL 1 OR NOT rem_pat_len EQUAL 0 OR NOT rem_conn EQUAL 0.12 )
    message( FATAL_ERROR "removed_power mismatch:\n${rem_json}" )
endif()
file( READ ${OUT}/removed_power.kicad_pro rem_text )
string( FIND "${rem_text}" "\"min_clearance\"" pos_clr )
string( FIND "${rem_text}" "\"min_connection\"" pos_conn )
string( FIND "${rem_text}" "\"min_copper_edge_clearance\"" pos_edge )
if( NOT ( pos_clr LESS pos_conn AND pos_conn LESS pos_edge ) )
    message( FATAL_ERROR "min_connection was not inserted in alphabetical order" )
endif()

# 7. Case-sensitive class name (power != POWER) succeeds.
run( case_sens ${IN} ok addclass power )
string( STRIP "${LAST_OUT}" cs_json )
string( JSON cs_len LENGTH "${cs_json}" classes )
if( NOT cs_len EQUAL 3 )
    message( FATAL_ERROR "case_sens: expected 3 classes" )
endif()

# 8. Starting from empty project ("none") builds minimal valid KiCad 10 file with only what was set.
run( from_none none ok
     set min_clearance=0.25
     addclass HS class HS track_width=0.15
     addpattern /CLK* HS
     tracks 0.2,0.4 vias 0.6/0.3 pairs 0.2/0.2/0 )
file( READ ${OUT}/from_none.kicad_pro none_text )
foreach( needle "\"min_clearance\": 0.25" "\"version\": 3" "\"version\": 5" "\"priority\": 2147483647" "\"name\": \"HS\"" "\"pattern\": \"/CLK*\"" )
    string( FIND "${none_text}" "${needle}" at )
    if( at LESS 0 )
        message( FATAL_ERROR "from_none: missing ${needle}" )
    endif()
endforeach()

# Emptying size lists keeps the leading all-zeros entry in the file and reports empty lists.
run( empty_lists ${OUT}/from_none.kicad_pro ok tracks - vias - pairs - )
string( STRIP "${LAST_OUT}" el_json )
string( JSON el_tw LENGTH "${el_json}" tracks )
string( JSON el_via LENGTH "${el_json}" vias )
string( JSON el_dp LENGTH "${el_json}" pairs )
if( NOT el_tw EQUAL 0 OR NOT el_via EQUAL 0 OR NOT el_dp EQUAL 0 )
    message( FATAL_ERROR "empty_lists: lists must be empty in JSON output" )
endif()
file( READ ${OUT}/empty_lists.kicad_pro el_text )
string( FIND "${el_text}" "0.0" z_at )
if( z_at LESS 0 )
    message( FATAL_ERROR "empty_lists: leading zero entry must be kept in file" )
endif()

# 9. Refusals (exit code 1, stderr message, no output file).
run( ref_neg_rule ${IN} refused set min_clearance=-0.1 )
run( ref_inf_rule ${IN} refused set min_clearance=inf )
run( ref_nan_rule ${IN} refused set min_clearance=nan )
run( ref_big_rule ${IN} refused set min_track_width=1001 )
run( ref_unknown_rule ${IN} refused set bogus_rule=0.2 )
run( ref_neg_class ${IN} refused class POWER clearance=-0.1 )
run( ref_big_class ${IN} refused class POWER clearance=1000.1 )
run( ref_clear_default ${IN} refused class Default clearance=- )
run( ref_drill_eq ${IN} refused class Default via_drill=0.6 )
run( ref_drill_gt ${IN} refused class Default via_drill=0.7 )
run( ref_dia_le ${IN} refused class Default via_diameter=0.3 )
run( ref_udrill_eq ${IN} refused class Default microvia_drill=0.3 )
run( ref_udia_le ${IN} refused class Default microvia_diameter=0.1 )
run( ref_via_list_eq ${IN} refused vias 0.5/0.5 )
run( ref_via_list_gt ${IN} refused vias 0.4/0.5 )
run( ref_tracks_neg ${IN} refused tracks -0.2 )
run( ref_tracks_big ${IN} refused tracks 1001 )
run( ref_pairs_neg ${IN} refused pairs 0.2/-0.1/0 )
run( ref_empty_class ${IN} refused addclass "" )
run( ref_dup_class ${IN} refused addclass POWER )
run( ref_dup_default ${IN} refused addclass Default )
run( ref_ren_default ${IN} refused renameclass Default Other )
run( ref_ren_empty ${IN} refused renameclass POWER "" )
run( ref_ren_dup ${IN} refused renameclass POWER Default )
run( ref_rem_default ${IN} refused removeclass Default )
run( ref_pat_missing_cls ${IN} refused addpattern /FOO* NOPE )
run( ref_pat_empty ${IN} refused addpattern "" POWER )
run( ref_rem_missing_pat ${IN} refused removepattern /NOPE* POWER )
