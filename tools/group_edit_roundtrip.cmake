# ctest helper: selection edits (several items at once) are one undo step each, and moving a
# selection there and back gives the input byte for byte.
set( SEL "fp:R1,fp:C1,track:0,via:0,shape:0,text:2" )
set( RECT "rect:100:70:160:115:touch" )
execute_process( COMMAND ${KPCLI} edit ${IN} ${OUT}
                         rotateitems ${SEL} 90 moveitems ${RECT} 3.5 -2.25 deleteitems ${SEL}
                         undo undo undo
                 RESULT_VARIABLE rc )

if( NOT rc EQUAL 0 )
    message( FATAL_ERROR "kpcli edit failed (${rc})" )
endif()

execute_process( COMMAND ${CMAKE_COMMAND} -E compare_files ${IN} ${OUT} RESULT_VARIABLE same )

if( NOT same EQUAL 0 )
    message( FATAL_ERROR "file after undo differs from the original" )
endif()

execute_process( COMMAND ${KPCLI} edit ${IN} ${OUT} moveitems ${SEL} 3.5 -2.25 moveitems ${SEL} -3.5 2.25
                 RESULT_VARIABLE rc )
execute_process( COMMAND ${CMAKE_COMMAND} -E compare_files ${IN} ${OUT} RESULT_VARIABLE same )

if( NOT rc EQUAL 0 OR NOT same EQUAL 0 )
    message( FATAL_ERROR "moving a selection there and back changed the file" )
endif()
