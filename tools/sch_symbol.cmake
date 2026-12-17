# ctest helper: run schedit ops on IN and compare the changed file with EXPECT (new UUIDs are
# blanked in both); undo of every op must give the input back.
file( REMOVE_RECURSE ${OUT} )
separate_arguments( OPS )
list( FILTER OPS EXCLUDE REGEX "^$" )

execute_process( COMMAND ${KPCLI} schedit ${IN} ${OUT}/edited ${OPS} RESULT_VARIABLE rc OUTPUT_VARIABLE log
                 ERROR_VARIABLE err )

if( NOT rc EQUAL 0 )
    message( FATAL_ERROR "kpcli schedit returned ${rc}:\n${log}${err}" )
endif()

get_filename_component( name ${EXPECT} NAME )
set( uuid "\"[0-9a-f]+-[0-9a-f]+-4[0-9a-f]+-[89ab][0-9a-f]+-[0-9a-f]+\"" )
file( READ ${OUT}/edited/${name} got )
file( READ ${EXPECT} want )

foreach( text got want )
    string( REPLACE "\r\n" "\n" ${text} "${${text}}" )
    string( REGEX REPLACE "\\(uuid ${uuid}\\)" "(uuid)" ${text} "${${text}}" )
endforeach()

if( NOT got STREQUAL want )
    message( FATAL_ERROR "${OUT}/edited/${name} is not as expected (${EXPECT}):\n${log}" )
endif()

# every op again, then as many undos
string( REGEX MATCHALL "\\[[^\n]*\\]: ok" steps "${log}" )
set( undo "" )

foreach( step ${steps} )
    list( APPEND undo undo )
endforeach()

execute_process( COMMAND ${KPCLI} schedit ${IN} ${OUT}/undone --all ${OPS} ${undo} RESULT_VARIABLE rc OUTPUT_VARIABLE log )
get_filename_component( dir ${IN} DIRECTORY )
execute_process( COMMAND ${CMAKE_COMMAND} -E compare_files ${dir}/${name} ${OUT}/undone/${name} RESULT_VARIABLE same )

if( NOT rc EQUAL 0 OR NOT same EQUAL 0 )
    message( FATAL_ERROR "undo does not give ${name} back (${rc}, ${same}):\n${log}" )
endif()
