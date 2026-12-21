# Board text conversion test (ctest boardtext_good_bad), run with cmake -P:
#   -DKPCLI=<kpcli> -DDIR=<samples/calc/boardtext> -DOUT=<scratch directory>
# Every good/*.nlboard converts (exit 0), twice to byte-identical files, and the result loads.
# Every bad/*.nlboard is refused (exit 1), writes no file, and lists every "; expect: REGEX" line.

file( REMOVE_RECURSE "${OUT}" )
file( MAKE_DIRECTORY "${OUT}" )

file( GLOB goods "${DIR}/good/*.nlboard" )
file( GLOB bads "${DIR}/bad/*.nlboard" )
list( LENGTH goods goodCount )
list( LENGTH bads badCount )

if( goodCount LESS 4 OR badCount LESS 20 )
    message( FATAL_ERROR "too few samples: ${goodCount} good, ${badCount} bad" )
endif()

foreach( f ${goods} )
    get_filename_component( name "${f}" NAME_WE )

    foreach( run a b )
        execute_process( COMMAND "${KPCLI}" boardtext "${f}" "${OUT}/${name}_${run}.kicad_pcb" --fp-dir "${DIR}/lib"
                         RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out )

        if( NOT rc EQUAL 0 )
            message( FATAL_ERROR "${name}: conversion failed (${rc})\n${out}" )
        endif()

    endforeach()

    file( SHA256 "${OUT}/${name}_a.kicad_pcb" ha )
    file( SHA256 "${OUT}/${name}_b.kicad_pcb" hb )

    if( NOT ha STREQUAL hb )
        message( FATAL_ERROR "${name}: two conversions of the same text differ" )
    endif()

    execute_process( COMMAND "${KPCLI}" stats "${OUT}/${name}_a.kicad_pcb" RESULT_VARIABLE rc OUTPUT_VARIABLE out
                     ERROR_VARIABLE out )

    if( NOT rc EQUAL 0 OR NOT out MATCHES "footprints: " )
        message( FATAL_ERROR "${name}: the board does not load\n${out}" )
    endif()

    message( STATUS "good ${name}: ok" )
endforeach()

foreach( f ${bads} )
    get_filename_component( name "${f}" NAME_WE )
    set( result "${OUT}/bad_${name}.kicad_pcb" )
    execute_process( COMMAND "${KPCLI}" boardtext "${f}" "${result}" --fp-dir "${DIR}/lib"
                     RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out )

    if( NOT rc EQUAL 1 )
        message( FATAL_ERROR "${name}: expected exit 1, got ${rc}\n${out}" )
    endif()

    if( EXISTS "${result}" )
        message( FATAL_ERROR "${name}: a board was written although the text has errors" )
    endif()

    file( STRINGS "${f}" expects REGEX "^; expect: " )

    if( NOT expects )
        message( FATAL_ERROR "${name}: no '; expect:' line" )
    endif()

    foreach( e ${expects} )
        string( REGEX REPLACE "^; expect: " "" re "${e}" )

        if( NOT out MATCHES "error: [^\n]*(${re})" )
            message( FATAL_ERROR "${name}: no error matching '${re}'\n${out}" )
        endif()

    endforeach()

    message( STATUS "bad ${name}: refused as expected" )
endforeach()

message( STATUS "boardtext: ${goodCount} good, ${badCount} bad, all as expected" )
