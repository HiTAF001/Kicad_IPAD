# ctest helper: schematic items turned four times, or mirrored twice, together give the input byte for
# byte; each group edit is one undo step.
set( SEL "R3+R4+wire:0+wire:1+label:0" )
file( REMOVE_RECURSE ${OUT} )
execute_process( COMMAND ${KPCLI} schedit ${IN} ${OUT}
                         rotateitems ${SEL} rotateitems ${SEL} rotateitems ${SEL} rotateitems ${SEL}
                         mirroritems ${SEL} x mirroritems ${SEL} x mirroritems ${SEL} y mirroritems ${SEL} y
                         save four
                         rotateitems ${SEL} mirroritems ${SEL} x undo undo save undone
                 RESULT_VARIABLE rc OUTPUT_VARIABLE log ERROR_VARIABLE err )

if( NOT rc EQUAL 0 )
    message( FATAL_ERROR "kpcli schedit returned ${rc}:\n${log}${err}" )
endif()

foreach( dir four undone )
    execute_process( COMMAND ${CMAKE_COMMAND} -E compare_files ${IN} ${OUT}/${dir}/pic_programmer.kicad_sch
                     RESULT_VARIABLE same )

    if( NOT same EQUAL 0 )
        message( FATAL_ERROR "${dir}: the schematic differs from the original" )
    endif()
endforeach()
