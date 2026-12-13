# ctest helper: a route through three parallel runs of other nets pushes all three aside (one
# undo step), and undoing it gives back the input byte for byte.
set( STROKE shove F.Cu 0.25 0.2 2 2 10 48 10 )
execute_process( COMMAND ${KPCLI} edit ${IN} ${OUT} ${STROKE} OUTPUT_VARIABLE log RESULT_VARIABLE rc )

if( NOT rc EQUAL 0 OR NOT log MATCHES "pushed=3/9 " OR NOT log MATCHES "commit: ok" )
    message( FATAL_ERROR "the route did not push the three runs aside:\n${log}" )
endif()

execute_process( COMMAND ${KPCLI} edit ${IN} ${OUT} ${STROKE} undo RESULT_VARIABLE rc )

if( NOT rc EQUAL 0 )
    message( FATAL_ERROR "kpcli edit failed (${rc})" )
endif()

execute_process( COMMAND ${CMAKE_COMMAND} -E compare_files ${IN} ${OUT} RESULT_VARIABLE same )

if( NOT same EQUAL 0 )
    message( FATAL_ERROR "file after undo differs from the original" )
endif()
