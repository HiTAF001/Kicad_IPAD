# kpcli bom against the lists in samples/calc/bom, grouped and one line per part
file( MAKE_DIRECTORY ${OUT} )

foreach( kind grouped single )
    set( flags )

    if( kind STREQUAL "single" )
        set( flags --single --no-dnp )
    endif()

    execute_process( COMMAND ${KPCLI} bom ${IN}/bom.kicad_sch ${flags} OUTPUT_FILE ${OUT}/${kind}.csv ERROR_QUIET
                     RESULT_VARIABLE failed )

    if( failed )
        message( FATAL_ERROR "kpcli bom ${flags} failed" )
    endif()

    execute_process( COMMAND ${CMAKE_COMMAND} -E compare_files --ignore-eol ${OUT}/${kind}.csv ${IN}/${kind}.csv
                     RESULT_VARIABLE different )

    if( different )
        message( FATAL_ERROR "the ${kind} list differs from ${IN}/${kind}.csv" )
    endif()
endforeach()
