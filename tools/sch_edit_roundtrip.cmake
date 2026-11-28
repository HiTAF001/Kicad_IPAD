# ctest helper: schematic edits on the sample hierarchy (root and sub-sheet), then undo of every
# edit must give back the original files byte for byte, one more undo must fail, and redo of every
# edit must give back the edited files (saved in the same run: new items get random uuids).
set( OPS
     move J1 5.08 2.54 drag R2 2.54 0 rotate R3 mirror R4 x field R3 Value 22K delete C3
     label 100.33 100.33 TEST_NET global 90 wire 210.82 68.58 219.71 68.58 219.71 64.77
     junction 219.71 68.58 noconnect 31.75 50.8 labeltext label:0 RENAMED
     sheet 1 move symbol:0 2.54 0 drag U1 0 2.54 rotate U1 mirror symbol:1 y )
set( STEPS 15 )
set( FILES pic_programmer.kicad_sch pic_sockets.kicad_sch )

file( REMOVE_RECURSE ${OUT} )
set( UNDO )
set( REDO )

foreach( i RANGE 1 ${STEPS} )
    list( APPEND UNDO undo )
    list( APPEND REDO redo )
endforeach()

# kpcli exits with 3 when an op fails
function( schedit aDir aExpect )
    execute_process( COMMAND ${KPCLI} schedit ${IN} ${OUT}/${aDir} ${ARGN}
                     RESULT_VARIABLE rc OUTPUT_VARIABLE log ERROR_VARIABLE err )

    if( NOT rc EQUAL aExpect )
        message( FATAL_ERROR "kpcli schedit (${aDir}) returned ${rc}, expected ${aExpect}:\n${log}${err}" )
    endif()
endfunction()

schedit( . 0 ${OPS} save edited ${UNDO} save undone ${REDO} save redone )
schedit( overundone 3 ${OPS} ${UNDO} undo )

get_filename_component( dir ${IN} DIRECTORY )

foreach( f ${FILES} )
    execute_process( COMMAND ${CMAKE_COMMAND} -E compare_files ${dir}/${f} ${OUT}/undone/${f} RESULT_VARIABLE same )

    if( NOT same EQUAL 0 )
        message( FATAL_ERROR "${f} after undo differs from the original" )
    endif()

    execute_process( COMMAND ${CMAKE_COMMAND} -E compare_files ${OUT}/edited/${f} ${OUT}/redone/${f} RESULT_VARIABLE same )

    if( NOT same EQUAL 0 )
        message( FATAL_ERROR "${f} after redo differs from the edited file" )
    endif()

    # the edits changed both files
    execute_process( COMMAND ${CMAKE_COMMAND} -E compare_files ${dir}/${f} ${OUT}/edited/${f} RESULT_VARIABLE same )

    if( same EQUAL 0 )
        message( FATAL_ERROR "${f} was not changed by the edits" )
    endif()
endforeach()
